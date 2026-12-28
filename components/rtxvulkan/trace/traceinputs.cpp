#include "traceinputs.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <span>
#include <string_view>

#include <volk.h>

#include <components/rtx/frame/bluenoise.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/specularalbedo.hpp>
#include <components/rtx/scene/lightgrid.hpp>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/wave.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/tracepipeline.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/scene/scenebuffers.hpp>
#include <components/rtxvulkan/shaders/shared/bindings.h>
#include <components/rtxvulkan/shaders/shared/tables.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

#include "fogvolume.hpp"
#include "tracemedia.hpp"

namespace Rtx
{
    namespace
    {
        /// Whether every table has an address, and each is aligned as the reference that reads it
        /// declares. Debug-only, through the assert that calls it.
        [[maybe_unused]] bool everyTableAddressed(const Shaders::GpuTables& tables)
        {
            const auto at
                = [](std::uint64_t address, std::uint32_t align) { return address != 0 && address % align == 0; };

            return at(tables.mNormalBlocks, Shaders::TABLE_ALIGN_BLOCKS)
                && at(tables.mTangentBlocks, Shaders::TABLE_ALIGN_BLOCKS)
                && at(tables.mTexCoordBlocks, Shaders::TABLE_ALIGN_BLOCKS)
                && at(tables.mColourBlocks, Shaders::TABLE_ALIGN_BLOCKS)
                && at(tables.mPositionBlocks, Shaders::TABLE_ALIGN_BLOCKS)
                && at(tables.mIndexBlocks, Shaders::TABLE_ALIGN_BLOCKS) && at(tables.mMeshes, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mInstances, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mMaterials, Shaders::TABLE_ALIGN_MATERIALS)
                && at(tables.mMaterialMaps, Shaders::TABLE_ALIGN_MATERIALS)
                && at(tables.mUnitTransforms, Shaders::TABLE_ALIGN_MATERIALS)
                && at(tables.mLayers, Shaders::TABLE_ALIGN_LAYERS) && at(tables.mMasks, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mLights, Shaders::TABLE_ALIGN_ROWS) && at(tables.mLightCells, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mLightList, Shaders::TABLE_ALIGN_ROWS) && at(tables.mBlueNoise, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mSpecularAlbedo, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mSprites, Shaders::TABLE_ALIGN_ROWS) && at(tables.mEmitters, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mTextureTexels, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mEmitterFrames, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mSpriteTileList, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mSpritePresence, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mLampLists, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mLampListsOut, Shaders::TABLE_ALIGN_ROWS)
                && at(tables.mShownExposure, Shaders::TABLE_ALIGN_ROWS);
        }

        /// Every stage on every binding, because one description of set zero serves the trace's
        /// launches and its dispatches.
        constexpr auto sStages = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_RAYGEN_BIT_KHR;
        constexpr auto sStorage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;

        /// Whether a deck that is drawn names a sheet at both ends of its blend. The shader mixes
        /// the two unconditionally — `CloudDeck::mBlend` — so a deck with a sheet and no sheet
        /// ahead is a read of the bindless array at a slot nothing holds, which loses the device.
        /// Debug-only, through the assert that calls it.
        [[maybe_unused]] bool deckNamesBothSheets(const Shaders::CloudDeck& deck)
        {
            return deck.mTexture == Shaders::NO_TEXTURE || deck.mNext != Shaders::NO_TEXTURE;
        }

        /// The structure, the hit counter, the frame itself, the sea and the fog's field, in the
        /// order the shader declares them. The tables a hit reads are in `GpuTables`; the channels
        /// the trace writes are `GBuffer`'s set.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::BIND_COUNT> sBindings = [] {
            std::array<VkDescriptorSetLayoutBinding, Shaders::BIND_COUNT> declared{};
            declared[Shaders::BIND_SCENE] = VkDescriptorSetLayoutBinding{ Shaders::BIND_SCENE,
                VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, sStages, nullptr };

            // The two storage buffers left: every table the shader reads travels as an address in
            // the frame block, and neither the hit counter — a harness facility — nor the glare
            // fader's query has a table to ride in.
            declared[Shaders::BIND_COUNTS]
                = VkDescriptorSetLayoutBinding{ Shaders::BIND_COUNTS, sStorage, 1, sStages, nullptr };
            declared[Shaders::BIND_SUN_GLARE]
                = VkDescriptorSetLayoutBinding{ Shaders::BIND_SUN_GLARE, sStorage, 1, sStages, nullptr };

            declared[Shaders::BIND_FRAME] = VkDescriptorSetLayoutBinding{ Shaders::BIND_FRAME,
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, sStages, nullptr };

            for (const std::uint32_t binding : { Shaders::BIND_WAVE_SURFACE, Shaders::BIND_WAVE_CURVATURE })
                declared[binding] = VkDescriptorSetLayoutBinding{ binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    Shaders::WAVE_CASCADES, sStages, nullptr };

            for (const std::uint32_t binding : { Shaders::BIND_RIPPLE_SURFACE, Shaders::BIND_RIPPLE_CURVATURE })
                declared[binding] = VkDescriptorSetLayoutBinding{ binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                    sStages, nullptr };

            // One volume rather than a cascade of tiles: the air has no near band and no far one, it
            // has a field read at three scales.
            declared[Shaders::BIND_FOG_FIELD] = VkDescriptorSetLayoutBinding{ Shaders::BIND_FOG_FIELD,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, sStages, nullptr };

            return declared;
        }();

        /// The composite's set: every launch's, and the frame as shown, which it composites the
        /// puffs over. Pushed with the rest because that launch reads everything else in it — the
        /// block, the bin through it, the air.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::BIND_COUNT + 1> sCompositeBindings = [] {
            std::array<VkDescriptorSetLayoutBinding, Shaders::BIND_COUNT + 1> declared{};
            std::ranges::copy(sBindings, declared.begin());
            declared[Shaders::BIND_SHOWN] = VkDescriptorSetLayoutBinding{ Shaders::BIND_SHOWN,
                VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, sStages, nullptr };
            return declared;
        }();

        /// A table made once on the host — the sampler's tile, the lobe's integrals — for the life
        /// of the trace's inputs, in a submit of its own.
        Buffer uploadOnce(const Device& device, std::span<const float> values, std::string_view name)
        {
            Batch batch(device.getPool());
            Buffer table = uploadBuffer(batch, values, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, name);
            batch.flush();
            return table;
        }

        /// Writes set 0 of a trace of `inputs` whose block is `constants`, in the table's order, short of the
        /// composite's shown frame.
        void writeInputs(DescriptorWrites& writes, const VkWriteDescriptorSetAccelerationStructureKHR& scene,
            const VisibilityInputs& inputs, const Buffer& constants)
        {
            writes.structure(Shaders::BIND_SCENE, scene);

            // The two buffers still bound: the hit counter, and the frame block every table is reached
            // through. Nothing bound here may be nothing: a null handle at the dispatch is undefined
            // and cost this renderer a device before the layers were asked.
            const Buffer& counts = inputs.mSubject.mCounts;
            assert(!counts.isEmpty() && "an input bound as nothing");
            assert(!constants.isEmpty() && "an input bound as nothing");
            writes.buffer(Shaders::BIND_COUNTS, counts.describe());
            writes.buffer(Shaders::BIND_FRAME, constants.describe());

            inputs.mSubject.mMedia.bindInto(writes);

            assert(!inputs.mSubject.mSunGlare.isEmpty() && "a trace with no glare query to count into");
            writes.buffer(Shaders::BIND_SUN_GLARE, inputs.mSubject.mSunGlare.describe());
        }

        /// The sets nothing pushes: the bindless textures a scene brought, the channels the trace writes, and the
        /// air in front of the camera. Each is written when what it names is made, and bound as it is.
        SharedSetBinds sharedOf(const VisibilityInputs& inputs)
        {
            return SharedSetBinds{ .mTextures = inputs.mSubject.mScene.getTextures(),
                .mChannels = inputs.mChannels.getSet(),
                .mVolume = inputs.mFogVolume.getSet() };
        }
    }

    TraceInputs::TraceInputs(
        const Device& device, const SetLayout& textures, const SetLayout& channels, const SetLayout& volume)
        : mBlueNoise(uploadOnce(device, sBlueNoise, "blue noise"))
        , mSpecularAlbedo(uploadOnce(device, std::span<const float>(sSpecularAlbedo), "specular albedo"))
        , mConstants(Buffer::deviceLocal(device.getMakers(), sizeof(Shaders::VisibilityConstants),
              VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "frame constants"))
        , mStages(computeLayout<Shaders::StageConstants>(device, sBindings,
              SharedSetLayouts{ .mTextures = &textures, .mChannels = &channels, .mVolume = &volume }))
        , mLaunches(traceLayout<NoConstants>(device, sBindings,
              SharedSetLayouts{ .mTextures = &textures, .mChannels = &channels, .mVolume = &volume }))
        , mComposite(traceLayout<Shaders::PuffConstants>(device, sCompositeBindings,
              SharedSetLayouts{ .mTextures = &textures, .mChannels = &channels, .mVolume = &volume }))
    {
    }

    void TraceInputs::write(const VkCommandBuffer commands, const VisibilityInputs& inputs,
        const Shaders::VisibilityConstants& constants) const
    {
        const DeviceScene& scene = inputs.mSubject.mScene;
        Shaders::VisibilityConstants described = constants;

        described.mScreen = screenBasisOf(described.mEyes.mWorld.mBasis);
        described.mPreviousScreen = screenBasisOf(described.mPrevious);
        inputs.mSubject.mMedia.describeFrame(scene.getOrigin(), described);

        // And where the lamps were binned, off the tables the placement built, for the same reason.
        const LightGrid& lamps = scene.getBuffers().getLightGrid();
        described.mLightGrid = Shaders::GpuLightGrid{
            .mOrigin = lamps.getOrigin(),
            .mInverseCell = lamps.getInverseCell(),
            .mSize = lamps.getSize(),
            .mCell = 1.0f / lamps.getInverseCell(),
        };

        // And how many froxels stand in front of the camera, off the volume that holds them, so the
        // three shaders that divide by it stop asking the driver for a number the host already has.
        described.mFogColumns = Shaders::uvec2(inputs.mFogVolume.getColumns(), inputs.mFogVolume.getRows());
        const VkExtent2D traced
            = inputs.mFogVolume.tracedFor(VkExtent2D{ described.mEyes.mWorld.mWidth, described.mEyes.mWorld.mHeight });
        described.mFogTraced = Shaders::uvec2(traced.width, traced.height);

        // And where every table is. Every address read here names a buffer that is alive when the
        // trace runs, because the placement buried what it displaced in the graveyard and nothing
        // between here and the submit grows a table.
        scene.describeTables(scene.getSlot(), described.mTables);
        described.mTables.mBlueNoise = mBlueNoise.addressFor();
        described.mTables.mSpecularAlbedo = mSpecularAlbedo.addressFor();

        // The trace's own, shaded and binned for this camera ahead of it (`SpriteTables`).
        const SpriteTables& sprites = inputs.mSprites;
        described.mTables.mSprites = sprites.mSprites;
        described.mTables.mEmitterFrames = sprites.mEmitterFrames;
        described.mTables.mSpriteTileList = sprites.mTileList;
        described.mTables.mSpritePresence = sprites.mPresence;
        described.mPuffsInFrame = sprites.mPuffs ? Shaders::PUFFS_DRAWN : 0u;
        described.mAir = inputs.mAir;
        described.mLobed = inputs.mSubject.mMapped ? 1u : 0u;

        // And the camera's lamp lists, the frame before's and this one's, the first read only where they stand for
        // this frame's tiles: written at this extent, by a frame a reprojection finds its way back to.
        const GBuffer& channels = inputs.mChannels;
        described.mTables.mLampLists = channels.getLampLists().addressFor();
        described.mTables.mLampListsOut = channels.getLampListsOut().addressFor();
        described.mLampListsHeld
            = channels.holdsLampLists() && described.mPrevious.mForward != Shaders::vec3() ? 1u : 0u;

        // And what the frame is shown at, which a glow is shown by (`shownWhiteAt`).
        described.mTables.mShownExposure = inputs.mExposure.addressFor();

        // Nothing addressed here may be nothing, and every address must be what its reference
        // claims. A descriptor bound as a null handle cost this renderer a device with no message;
        // an address of nought or one off its claimed alignment is the same mistake one step later,
        // and the device says even less about it.
        assert(everyTableAddressed(described.mTables) && "a table addressed as nothing, or not as its block declares");
        assert(deckNamesBothSheets(described.mClouds) && "a deck drawn from one sheet and no sheet ahead");

        // A few hundred bytes, so an inline write that runs in queue order, against the launches
        // and the dispatches that read the block as a uniform.
        mConstants.updateInline(commands, Use::sBufferUniformRead, std::as_bytes(std::span(&described, 1)));
    }

    void TraceInputs::push(const VkCommandBuffer commands, const TraceBind bind, const VisibilityInputs& inputs) const
    {
        const BindTarget target = bind == TraceBind::Stages
            ? BindTarget{ .mPoint = VK_PIPELINE_BIND_POINT_COMPUTE, .mLayout = mStages }
            : BindTarget{ .mPoint = VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, .mLayout = mLaunches };

        const VkAccelerationStructureKHR scene = inputs.mSubject.mScene.getAcceleration().getTopLevel();
        const VkWriteDescriptorSetAccelerationStructureKHR sceneWrite{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .pNext = nullptr,
            .accelerationStructureCount = 1,
            .pAccelerationStructures = &scene,
        };
        DescriptorWrites writes(target.mLayout);
        writeInputs(writes, sceneWrite, inputs, mConstants);
        pushDescriptors(commands, target, writes);
        bindSets(commands, target, sharedOf(inputs));
    }

    void TraceInputs::pushComposite(
        const VkCommandBuffer commands, const VisibilityInputs& inputs, const Image& shown) const
    {
        const BindTarget target{ .mPoint = VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, .mLayout = mComposite };

        const VkAccelerationStructureKHR scene = inputs.mSubject.mScene.getAcceleration().getTopLevel();
        const VkWriteDescriptorSetAccelerationStructureKHR sceneWrite{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .pNext = nullptr,
            .accelerationStructureCount = 1,
            .pAccelerationStructures = &scene,
        };
        DescriptorWrites writes(target.mLayout);
        writeInputs(writes, sceneWrite, inputs, mConstants);
        assert(!shown.isEmpty() && "a composite over no frame");
        writes.image(Shaders::BIND_SHOWN, shown.describeStorage());
        pushDescriptors(commands, target, writes);
        bindSets(commands, target, sharedOf(inputs));
    }
}
