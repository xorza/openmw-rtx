#include "visibilitypass.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <volk.h>

#include <components/rtx/common/error.hpp>
#include <components/rtx/common/parallel.hpp>
#include <components/rtx/frame/bluenoise.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/specularalbedo.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/scene/lightgrid.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/wave.h>
#include <components/rtxvulkan/device/commands.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/gputimer.hpp>
#include <components/rtxvulkan/device/handles.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/batch.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/validation.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/scene/scenebuffers.hpp>
#include <components/rtxvulkan/shaders/shared/bindings.h>
#include <components/rtxvulkan/shaders/shared/fogvolume.h>
#include <components/rtxvulkan/shaders/shared/tables.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

#include "fogvolume.hpp"
#include "ripplepass.hpp"
#include "spritebin.hpp"
#include "tracemedia.hpp"
#include "tuplequeue.hpp"
#include "wavepass.hpp"

namespace Rtx
{
    namespace
    {
        /// Every trace module a kernel of the pass runs, which its shader code reads once.
        constexpr std::array<std::string_view, 13> sTraceModules{ "visibility.comp.spv", "paint.comp.spv",
            "direct.comp.spv", "media.comp.spv", "panes.comp.spv", "bounce.comp.spv", "landing.comp.spv",
            "unbounced.comp.spv", "fogscatter.rgen.spv", "fogdepth.rgen.spv", "spritecomposite.rgen.spv",
            "spriteshelter.rgen.spv", "spriteemitters.rgen.spv" };

        /// One word per `constant_id` for `tuple`, with nothing counted and no stage named.
        constexpr std::array<std::uint32_t, Shaders::SPEC_COUNT> wordsOf(const VisibilityVariant& tuple)
        {
            std::array<std::uint32_t, Shaders::SPEC_COUNT> words{};
            words[Shaders::SPEC_HAS_SEA] = tuple.mSea ? 1u : 0u;
            words[Shaders::SPEC_HAS_MAPS] = tuple.mMaps ? 1u : 0u;
            words[Shaders::SPEC_HAS_RELIEF] = tuple.mRelief ? 1u : 0u;
            return words;
        }

        /// The words of the whole tuple, which the kernels made once and not per tuple run under.
        constexpr std::array<std::uint32_t, Shaders::SPEC_COUNT> sWholeSky = wordsOf(VisibilityVariant{});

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
        /// launches and the fog volume's dispatch.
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
        /// of the pass, in a submit of its own.
        Buffer uploadOnce(const Device& device, std::span<const float> values, std::string_view name)
        {
            Batch batch(device.getPool());
            Buffer table = uploadBuffer(batch, values, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, name);
            batch.flush();
            return table;
        }

        /// Dispatches the bound stage over `list` (`STAGE_LIST_*`, `STAGE_DISPATCH_LANDING`): the list's
        /// indirect dispatch, which the stage before counted up as it appended.
        void dispatchOver(VkCommandBuffer commands, const GBuffer& channels, const std::uint32_t list)
        {
            const Buffer& tiles = channels.getStageTiles();
            tiles.nameForNext();
            vkCmdDispatchIndirect(commands, tiles.getHandle(), VkDeviceSize{ 4 } * list * sizeof(std::uint32_t));
        }

        /// The tuple the kernel of a stage's class `kind` (`STAGE_CLASS_*`) runs in a frame of the tuple `frame`: the
        /// frame's sea, and its maps and its relief only where the class reads them.
        VisibilityVariant classTupleOf(const VisibilityVariant frame, const std::uint32_t kind)
        {
            return VisibilityVariant{
                .mSea = frame.mSea,
                .mMaps = frame.mMaps && kind >= Shaders::STAGE_CLASS_MAPS,
                .mRelief = frame.mRelief && kind == Shaders::STAGE_CLASS_RELIEF,
            };
        }

        /// How a stage runs: over every pixel, over a list, or over a list a class with a kernel a class, as
        /// Uncharted 4's deferred pass runs a permutation a tile by its material features (`STAGE_CLASSES`).
        enum class Runs
        {
            Everywhere,
            List,
            ClassLists,
        };

        /// One of the trace's stages: its module, the name its kernels are made under, the zone it
        /// is timed in, how it runs, and the list it runs over, or the first of its classes' lists.
        struct Stage
        {
            std::string_view mModule;
            std::string_view mName;
            FrameZone mZone;
            Runs mRuns;
            std::uint32_t mList;
        };

        /// The trace's stages in the order a frame runs them, a row at each stage's `Kernel`
        /// (`docs/architecture.md`, "A stage a kernel, in one fixed order"), every one a dispatch and not a launch,
        /// since every ray it casts is a ray query (`visibility.comp`). The trace over every pixel, which lists the
        /// tiles the shafts and layers stand in and those where the eye met the sea; the water's walk over those; the
        /// paint of the solids a layer lies on, timed with the direct light it is lit by; the solid's direct light; the
        /// sun's shafts through the water, where `hasMedia`; the layers laid over that light; the bounce and its
        /// landing, once for each of the frame's bounce rays (`landingDispatch`); and in their place, where no bounce
        /// is traced, the ambient's stage.
        constexpr std::array<Stage, 9> sTraceStages{ {
            { "visibility.comp.spv", "visibility", FrameZone::Trace, Runs::Everywhere, 0 },
            { "visibility.comp.spv", "water", FrameZone::Water, Runs::List, Shaders::STAGE_LIST_WATER },
            { "paint.comp.spv", "paint", FrameZone::Direct, Runs::List, Shaders::STAGE_LIST_PAINT },
            { "direct.comp.spv", "direct", FrameZone::Direct, Runs::ClassLists, Shaders::STAGE_LIST_SOLID },
            { "media.comp.spv", "media", FrameZone::Media, Runs::List, Shaders::STAGE_LIST_MEDIA },
            { "panes.comp.spv", "panes", FrameZone::Panes, Runs::ClassLists, Shaders::STAGE_LIST_PANES },
            { "bounce.comp.spv", "bounce", FrameZone::Bounce, Runs::ClassLists, Shaders::STAGE_LIST_SOLID },
            { "landing.comp.spv", "landing", FrameZone::Landing, Runs::List, Shaders::STAGE_DISPATCH_LANDING },
            { "unbounced.comp.spv", "unbounced", FrameZone::Bounce, Runs::ClassLists, Shaders::STAGE_LIST_SOLID },
        } };
    }

    VisibilityVariant VisibilityVariant::resolve(const TraceSubject& subject)
    {
        return VisibilityVariant{
            .mSea = subject.mSea,
            .mMaps = subject.mMapped,

            // A relief is read through a normal map, so a scene with none has none to march.
            .mRelief = subject.mMapped && subject.mRelief,
        };
    }

    std::uint32_t VisibilityVariant::index() const
    {
        return (mSea ? 1u : 0u) | (mMaps ? 2u : 0u) | (mRelief ? 4u : 0u);
    }

    std::string VisibilityVariant::describe(const std::string_view kernel) const
    {
        std::string name(kernel);
        if (mSea)
            name += " sea";
        if (mMaps)
            name += " maps";
        if (mRelief)
            name += " relief";
        return name;
    }

    VisibilityPass::VisibilityPass(const Device& device, const SetLayout& textureLayout, const SetLayout& channelLayout,
        const SetLayout& volumeLayout, bool counting, const bool specialize, const UpscaleMasks masks)
        : mDevice(device)
        , mBlueNoise(uploadOnce(device, sBlueNoise, "blue noise"))
        , mSpecularAlbedo(uploadOnce(device, std::span<const float>(sSpecularAlbedo), "specular albedo"))
        , mConstants(Buffer::deviceLocal(device, sizeof(Shaders::VisibilityConstants),
              VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "frame constants"))
        , mCounting(counting ? 1u : 0u)
        , mUpscaleMasks(masks == UpscaleMasks::Written ? 1u : 0u)
        , mSpecialize(specialize)
        , mTextureLayout(&textureLayout)
        , mChannelLayout(&channelLayout)
        , mVolumeLayout(&volumeLayout)
    {
        compileEvery();
    }

    void VisibilityPass::compileEvery()
    {
        // Queued after the full tuple, which takes seconds a kernel where these take tens of
        // milliseconds: a hand takes up whatever is next, and a tuple taken last is the whole batch
        // waiting on one hand.
        constexpr std::array singles{ Kernel::Depth, Kernel::Integrate, Kernel::SpriteComposite, Kernel::SpriteShelter,
            Kernel::SpriteEmitters, Kernel::LampLists };

        // **The full tuple first, on every hand**, which every frame draws with until its own is made:
        // its constants are all true and the shaders' own tests answer the rest. Its froxels' launch
        // as well, which answers for every tuple whose own is not made yet (`scatterPipelineFor`).
        static_assert(
            sTraceStages.size() == sStageCount && static_cast<std::size_t>(Kernel::Unbounced) + 1 == sStageCount,
            "a stage with no row, or a row with no stage");
        const VisibilityVariant full{};
        std::vector<Wanted> drawing;
        drawing.reserve(sStageCount + 1 + singles.size());
        for (std::size_t stage = 0; stage < sStageCount; ++stage)
            drawing.push_back(Wanted{ .mKernel = static_cast<Kernel>(stage), .mVariant = full });
        drawing.push_back(Wanted{ .mKernel = Kernel::Scatter, .mVariant = full });
        for (const Kernel single : singles)
            drawing.push_back(Wanted{ .mKernel = single });

        // So that a hand's validation error reaches whoever asked for these pipelines. The
        // layers report on the thread that made the call, and the log files by thread because the
        // test binary runs tests in parallel against one of them — an error left filed under a
        // hand is one nobody ever collects.
        const std::thread::id caller = std::this_thread::get_id();

        const auto count = static_cast<std::uint32_t>(drawing.size());
        mCompiling.start("kernel compile", count,
            [this, caller, drawing = std::move(drawing)](const std::stop_token& stop, Job& job) {
                mCode.emplace(mDevice, sTraceModules);
                runInParallel(
                    "compile hand", drawing.size(), Hands::Every, stop,
                    [caller, log = mDevice.getValidationLog()] { return AdoptedThread(log, caller); },
                    [&](const std::size_t at) {
                        compile(drawing[at]);
                        job.advance();
                    });

                // A table stopped half way is not one to answer `kernels` with.
                if (stop.stop_requested())
                    throw std::runtime_error("the kernel compile was stopped");
                if (!mSpecialize)
                    mCode.reset();
            });

        if (!mSpecialize)
            return;

        // **Every other tuple behind it, on half the hands**, each made whole before a frame may take
        // it (`variantFor`): the game runs meanwhile, and half the processors are its. After the full
        // tuple, whose compile they would slow. **A kernel a turn**, so a stop waits for one compile
        // and not a tuple's six or seven, and a tuple made when its last kernel lands.
        mSpecializing.start(
            "tuple compile", VisibilityVariant::sMade - 1, [this, caller](const std::stop_token& stop, Job& job) {
                while (!mCompiling.waitFor(std::chrono::milliseconds(100)).isDone())
                    if (stop.stop_requested())
                        throw std::runtime_error("the tuple compile was stopped");

                // The order matters less than the tuple a frame waits on, which the queue takes first. A relief only
                // beside the maps, which `resolve` never asks without them: the march reads a normal map.
                std::vector<Wanted> kernels;
                std::vector<TupleRun> runs;
                for (const bool sea : { false, true })
                    for (const bool maps : { false, true })
                        for (const bool relief : { false, true })
                        {
                            const VisibilityVariant tuple{ .mSea = sea, .mMaps = maps, .mRelief = relief };
                            if (tuple.index() == VisibilityVariant{}.index() || (relief && !maps))
                                continue;

                            const std::size_t first = kernels.size();
                            for (std::size_t stage = 0; stage < sStageCount; ++stage)
                                if (runsStage(static_cast<Kernel>(stage), tuple, true))
                                    kernels.push_back(
                                        Wanted{ .mKernel = static_cast<Kernel>(stage), .mVariant = tuple });
                            if (!tuple.mMaps)
                                kernels.push_back(Wanted{ .mKernel = Kernel::Scatter, .mVariant = tuple });
                            runs.push_back(TupleRun{ .mTuple = tuple.index(),
                                .mItems = static_cast<std::uint32_t>(kernels.size() - first) });
                        }
                assert(runs.size() == VisibilityVariant::sMade - 1 && "a tuple made that the count leaves out");
                TupleQueue queue(runs, VisibilityVariant::sCount);

                // Each turn claims one kernel and every kernel is one turn's, so no turn finds none.
                runInParallel(
                    "tuple hand", queue.getItemCount(), Hands::Half, stop,
                    [caller, log = mDevice.getValidationLog()] { return AdoptedThread(log, caller); },
                    [&](std::size_t) {
                        const Wanted& wanted = kernels[queue.claim(mWanted.load(std::memory_order_relaxed))];
                        compile(wanted);
                        if (queue.land(wanted.mVariant.index()))
                        {
                            mMade[wanted.mVariant.index()].store(true, std::memory_order_release);
                            job.advance();
                        }
                    });

                if (stop.stop_requested())
                    throw std::runtime_error("the tuple compile was stopped");
                mCode.reset();
            });
    }

    void VisibilityPass::compile(const Wanted& wanted)
    {
        const VisibilityVariant variant = wanted.mVariant;

        // One word per `constant_id`. The volume traces no primary ray and so adds no miss, but its
        // froxels are a boundary the finiteness count watches, so it counts under the same word as
        // the trace.
        std::array<std::uint32_t, Shaders::SPEC_COUNT> specialization = wordsOf(variant);
        specialization[Shaders::SPEC_COUNTING] = mCounting;
        specialization[Shaders::SPEC_UPSCALE_MASKS] = mUpscaleMasks;
        specialization[Shaders::SPEC_WATER_STAGE] = wanted.mKernel == Kernel::Water ? 1u : 0u;

        switch (wanted.mKernel)
        {
            case Kernel::Visibility:
            case Kernel::Water:
            case Kernel::Paint:
            case Kernel::Direct:
            case Kernel::Media:
            case Kernel::Panes:
            case Kernel::Bounce:
            case Kernel::Landing:
            case Kernel::Unbounced:
            {
                // One pipeline for the tuples a stage reads alike: a constant its module does not read compiles to the
                // same kernel either way (the bounce's and the unbounced stage's read neither the sun nor the moons,
                // the media's no maps and no mod's maps: 164 of the 648 stage pipelines a first start made). The first
                // hand to want the canonical tuple's makes it; one that wants it meanwhile waits, and a hand never
                // waits on one nobody is making.
                const auto at = static_cast<std::size_t>(wanted.mKernel);
                const Stage& stage = sTraceStages[at];
                const VisibilityVariant canonical = canonicalOf(wanted.mKernel, variant);
                const std::uint32_t made = canonical.index();
                bool makes = false;
                {
                    std::unique_lock lock(mCanonicalMutex);
                    Canonical& state = mCanonical[at][made];
                    if (state == Canonical::Unclaimed)
                    {
                        state = Canonical::Making;
                        makes = true;
                    }
                    else
                    {
                        mCanonicalMade.wait(lock, [&] { return state != Canonical::Making; });
                        if (state == Canonical::Failed)
                            throw DeviceError("the trace's " + canonical.describe(stage.mName)
                                + " pipeline failed on another compile hand");
                    }
                }
                if (makes)
                {
                    std::array<std::uint32_t, Shaders::SPEC_COUNT> words = wordsOf(canonical);
                    words[Shaders::SPEC_COUNTING] = specialization[Shaders::SPEC_COUNTING];
                    words[Shaders::SPEC_UPSCALE_MASKS] = specialization[Shaders::SPEC_UPSCALE_MASKS];
                    words[Shaders::SPEC_WATER_STAGE] = specialization[Shaders::SPEC_WATER_STAGE];
                    std::unique_ptr<ComputePipeline<Shaders::StageConstants>> pipeline;
                    try
                    {
                        pipeline = std::make_unique<ComputePipeline<Shaders::StageConstants>>(mDevice, sBindings,
                            sharedSets(), *mCode, stage.mModule, canonical.describe(stage.mName), words,
                            SubgroupSize::ThirtyTwo);
                    }
                    catch (...)
                    {
                        {
                            const std::scoped_lock lock(mCanonicalMutex);
                            mCanonical[at][made] = Canonical::Failed;
                        }
                        mCanonicalMade.notify_all();
                        throw;
                    }
                    {
                        const std::scoped_lock lock(mCanonicalMutex);
                        mKernels.mMadeStages[at][made] = std::move(pipeline);
                        mCanonical[at][made] = Canonical::Made;
                    }
                    mCanonicalMade.notify_all();
                }
                const std::scoped_lock lock(mCanonicalMutex);
                mKernels.mStages[at][variant.index()] = mKernels.mMadeStages[at][made].get();
                return;
            }
            case Kernel::Scatter:
                mKernels.mScatter[variant.index()] = std::make_unique<TracePipeline<NoConstants>>(mDevice, sBindings,
                    sharedSets(), *mCode, "fogscatter.rgen.spv", variant.describe("fog scatter"), specialization);
                return;
            // From here on no tuple of the sky: each is made at the whole sky and counting nothing, once. The whole sky
            // computes what each tuple would, since a constant a tuple sets false stands in front of a runtime test
            // that already answers no (`variants.glsl`), and what a tuple would take out is a few hundredths of a
            // millisecond, against a pipeline more each to compile cold. Handed those words and not left to the GLSL's
            // defaults, so that no constant a module reads takes a default in silence (`specializationDisagreement`).
            case Kernel::Depth:
                mKernels.mDepth = std::make_unique<TracePipeline<NoConstants>>(
                    mDevice, sBindings, sharedSets(), *mCode, "fogdepth.rgen.spv", "fog depth", sWholeSky);
                return;
            case Kernel::Integrate:
                mKernels.mIntegrate = std::make_unique<ComputePipeline<NoConstants>>(
                    mDevice, sBindings, sharedSets(), "fogintegrate.comp.spv", "fog integrate", sWholeSky);
                return;
            case Kernel::SpriteComposite:
                mKernels.mSpriteComposite
                    = std::make_unique<TracePipeline<Shaders::PuffConstants>>(mDevice, sCompositeBindings, sharedSets(),
                        *mCode, "spritecomposite.rgen.spv", "sprite composite", sWholeSky);
                return;
            case Kernel::SpriteShelter:
                mKernels.mSpriteShelter = std::make_unique<TracePipeline<NoConstants>>(
                    mDevice, sBindings, sharedSets(), *mCode, "spriteshelter.rgen.spv", "sprite shelter", sWholeSky);
                return;
            case Kernel::SpriteEmitters:
                mKernels.mSpriteEmitters = std::make_unique<TracePipeline<NoConstants>>(
                    mDevice, sBindings, sharedSets(), *mCode, "spriteemitters.rgen.spv", "sprite emitters", sWholeSky);
                return;
            case Kernel::LampLists:
                mKernels.mLampLists = std::make_unique<ComputePipeline<NoConstants>>(
                    mDevice, sBindings, sharedSets(), "lamplists.comp.spv", "lamp lists", sWholeSky);
                return;
        }
    }

    JobProgress VisibilityPass::awaitKernels(const KernelSet set, const std::chrono::milliseconds patience) const
    {
        const std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + patience;
        const JobProgress drawing = mCompiling.waitFor(patience);
        if (set == KernelSet::Drawing || !mSpecialize)
            return drawing;

        const std::uint32_t tuples = VisibilityVariant::sMade - 1;
        if (!drawing.isDone())
            return JobProgress{ .mMade = drawing.mMade, .mCount = drawing.mCount + tuples };

        const auto left
            = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
        const JobProgress made = mSpecializing.waitFor(std::max(left, std::chrono::milliseconds::zero()));
        return JobProgress{ .mMade = drawing.mCount + made.mMade, .mCount = drawing.mCount + made.mCount };
    }

    void VisibilityPass::listKernels(std::vector<NamedKernel>& out) const
    {
        const Kernels& made = kernels();
        if (mSpecialize)
            mSpecializing.wait();
        for (std::size_t stage = 0; stage < sStageCount; ++stage)
            for (std::uint32_t tuple = 0; tuple < VisibilityVariant::sCount; ++tuple)
                if (const auto* const kernel = made.mStages[stage][tuple]; kernel != nullptr)
                    out.push_back(NamedKernel{ sTraceStages[stage].mName, kernel, tuple });
        for (std::uint32_t tuple = 0; tuple < VisibilityVariant::sCount; ++tuple)
            if (const auto& kernel = made.mScatter[tuple]; kernel != nullptr)
                out.push_back(NamedKernel{ "fog scatter", kernel.get(), tuple });
        const std::uint32_t whole = VisibilityVariant{}.index();
        out.push_back(NamedKernel{ "fog depth", made.mDepth.get(), whole });
        out.push_back(NamedKernel{ "sprite composite", made.mSpriteComposite.get(), whole });
        out.push_back(NamedKernel{ "sprite shelter", made.mSpriteShelter.get(), whole });
        out.push_back(NamedKernel{ "sprite emitters", made.mSpriteEmitters.get(), whole });
        out.push_back(NamedKernel{ "fog integrate", made.mIntegrate.get(), whole });
        out.push_back(NamedKernel{ "lamp lists", made.mLampLists.get(), whole });
    }

    const VisibilityPass::Kernels& VisibilityPass::kernels() const
    {
        mCompiling.wait();
        return mKernels;
    }

    bool VisibilityPass::isMade(const VisibilityVariant tuple) const
    {
        return mMade[tuple.index()].load(std::memory_order_acquire);
    }

    VisibilityVariant VisibilityPass::variantFor(const VisibilityInputs& inputs) const
    {
        const VisibilityVariant wanted = VisibilityVariant::resolve(inputs.mSubject);
        if (isMade(wanted))
            return wanted;

        mWanted.store(wanted.index(), std::memory_order_relaxed);
        return VisibilityVariant{};
    }

    const ComputePipeline<Shaders::StageConstants>& VisibilityPass::kernelOf(
        const TupleKernels& stage, const VisibilityVariant variant)
    {
        const ComputePipeline<Shaders::StageConstants>* const held = stage[variant.index()];
        assert(held != nullptr && "a tuple `compileEvery` did not make");

        return *held;
    }

    VisibilityVariant VisibilityPass::canonicalOf(const Kernel stage, VisibilityVariant variant) const
    {
        const std::span<const ModuleSpecConstant> read
            = mCode->specConstantsOf(sTraceStages[static_cast<std::size_t>(stage)].mModule);
        const auto reads = [&](const std::uint32_t id) {
            return std::ranges::any_of(read, [id](const ModuleSpecConstant& constant) { return constant.mId == id; });
        };
        const VisibilityVariant full{};
        if (!reads(Shaders::SPEC_HAS_SEA))
            variant.mSea = full.mSea;

        // **The trace and the water's stage read the maps in every tuple**: they resolve no surface, so the maps cost
        // them no register (`docs/research/2026-11-19-one-kernel-registers.md`), and the lobe's channels are theirs to
        // write at every pixel, which a tile's kernel with no maps leaves as they are (`stageClassOf`).
        if (!reads(Shaders::SPEC_HAS_MAPS) || stage == Kernel::Visibility || stage == Kernel::Water)
            variant.mMaps = full.mMaps;
        if (!reads(Shaders::SPEC_HAS_RELIEF))
            variant.mRelief = variant.mMaps;
        return variant;
    }

    bool VisibilityPass::hasMedia(const VisibilityVariant variant, const bool sunUp)
    {
        return sunUp && variant.mSea;
    }

    bool VisibilityPass::runsStage(const Kernel stage, const VisibilityVariant variant, const bool sunUp)
    {
        switch (stage)
        {
            case Kernel::Visibility:
            case Kernel::Paint:
            case Kernel::Direct:
            case Kernel::Panes:
            case Kernel::Bounce:
            case Kernel::Landing:
            case Kernel::Unbounced:
                return true;
            case Kernel::Water:
                return variant.mSea;
            case Kernel::Media:
                return hasMedia(variant, sunUp);
            case Kernel::Scatter:
            case Kernel::Depth:
            case Kernel::Integrate:
            case Kernel::SpriteComposite:
            case Kernel::SpriteShelter:
            case Kernel::SpriteEmitters:
            case Kernel::LampLists:
                break;
        }
        assert(false && "a kernel asked of that is no trace stage");
        return false;
    }

    const TracePipeline<NoConstants>& VisibilityPass::scatterPipelineFor(VisibilityVariant variant) const
    {
        variant.mMaps = false;
        variant.mRelief = false;
        const std::uint32_t at = isMade(variant) ? variant.index() : VisibilityVariant{}.index();
        const std::unique_ptr<TracePipeline<NoConstants>>& held = kernels().mScatter[at];
        assert(held != nullptr && "a tuple `compileEvery` made no scatter kernel for");

        return *held;
    }

    SharedSetLayouts VisibilityPass::sharedSets() const
    {
        return SharedSetLayouts{ .mTextures = mTextureLayout, .mChannels = mChannelLayout, .mVolume = mVolumeLayout };
    }

    void VisibilityPass::writeConstants(VkCommandBuffer commands, const Shaders::VisibilityConstants& described) const
    {
        // A few hundred bytes, so an inline write that runs in queue order, against the launches
        // and the dispatch that read the block as a uniform.
        mConstants.updateInline(commands, Use::sBufferUniformRead, std::as_bytes(std::span(&described, 1)));
    }

    void VisibilityPass::pushInputs(
        VkCommandBuffer commands, const Pipeline& pipeline, const VisibilityInputs& inputs, const Image* shown) const
    {
        assert(inputs.mSubject.mCounts != nullptr && "a launch handed no census");
        const GBuffer& buffer = inputs.mChannels;
        const Buffer& counts = *inputs.mSubject.mCounts;

        const VkAccelerationStructureKHR scene = inputs.mSubject.mScene->getAcceleration().getTopLevel();
        const VkWriteDescriptorSetAccelerationStructureKHR sceneWrite{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .pNext = nullptr,
            .accelerationStructureCount = 1,
            .pAccelerationStructures = &scene,
        };
        DescriptorWrites writes(pipeline);
        writes.structure(Shaders::BIND_SCENE, sceneWrite);

        // The two buffers still bound: the hit counter, and the frame block every table is reached
        // through. Nothing bound here may be nothing: a null handle at the dispatch is undefined
        // and cost this renderer a device before the layers were asked.
        assert(!counts.isEmpty() && "an input bound as nothing");
        assert(!mConstants.isEmpty() && "an input bound as nothing");
        writes.buffer(Shaders::BIND_COUNTS, counts.describe());
        writes.buffer(Shaders::BIND_FRAME, mConstants.describe());

        inputs.mSubject.mMedia->bindInto(writes);

        assert(inputs.mSubject.mSunGlare != nullptr && !inputs.mSubject.mSunGlare->isEmpty()
            && "a trace with no glare query to count into");
        writes.buffer(Shaders::BIND_SUN_GLARE, inputs.mSubject.mSunGlare->describe());

        if (shown != nullptr)
        {
            assert(!shown->isEmpty() && "a composite over no frame");
            writes.image(Shaders::BIND_SHOWN, shown->describeStorage());
        }

        pushDescriptors(commands, pipeline, writes);

        // The three sets nothing pushes: the bindless textures a scene brought, the channels the
        // trace writes, and the air in front of the camera. Each is written when what it names is
        // made, and bound as it is.
        bindSets(commands, pipeline,
            SharedSetBinds{ .mTextures = inputs.mSubject.mScene->getTextures(),
                .mChannels = buffer.getSet(),
                .mVolume = inputs.mFogVolume.getSet() });
    }

    void VisibilityPass::writeFrame(VkCommandBuffer commands, const VisibilityInputs& inputs,
        const SpriteTables& sprites, const Shaders::VisibilityConstants& constants) const
    {
        assert(inputs.mSubject.mScene != nullptr && inputs.mSubject.mMedia != nullptr
            && "a trace of no scene, or in no media");

        Shaders::VisibilityConstants described = constants;

        described.mScreen = screenBasisOf(described.mEyes.mWorld.mBasis);
        described.mPreviousScreen = screenBasisOf(described.mPrevious);
        inputs.mSubject.mMedia->describeFrame(described);

        // And where the lamps were binned, off the tables the placement built, for the same reason.
        const LightGrid& lamps = inputs.mSubject.mScene->getBuffers().getLightGrid();
        described.mLightGrid = Shaders::GpuLightGrid{
            .mOrigin = lamps.getOrigin(),
            .mInverseCell = lamps.getInverseCell(),
            .mSize = lamps.getSize(),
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
        inputs.mSubject.mScene->describeTables(inputs.mSubject.mScene->getSlot(), described.mTables);
        described.mTables.mBlueNoise = mBlueNoise.addressFor();
        described.mTables.mSpecularAlbedo = mSpecularAlbedo.addressFor();

        // The trace's own, shaded and binned for this camera ahead of it (`SpriteTables`).
        described.mTables.mSprites = sprites.mSprites;
        described.mTables.mEmitterFrames = sprites.mEmitterFrames;
        described.mTables.mSpriteTileList = sprites.mTileList;
        described.mTables.mSpritePresence = sprites.mPresence;
        described.mPuffsInFrame
            = (sprites.mPuffs ? Shaders::PUFFS_DRAWN : 0u) | (sprites.mLitPuffs ? Shaders::PUFFS_LIT : 0u);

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

        writeConstants(commands, described);
    }

    void VisibilityPass::recordSpriteShelter(const VkCommandBuffer commands, const VisibilityInputs& inputs,
        const Shaders::VisibilityConstants& constants, const std::uint32_t count, GpuTimer* const timer) const
    {
        // Nearly every frame: nothing falls, or what falls is the kind a roof does not stop. A
        // frame with sprites and no shelter pays no launch for it.
        if (constants.mShelterHeight <= 0.0f || count == 0)
            return;

        const GpuZone timed(timer, commands, FrameZone::Shelter);

        const auto& shelter = *kernels().mSpriteShelter;
        bind(commands, shelter);
        pushInputs(commands, shelter, inputs);

        // One invocation a sprite, over the bin's own copy of the list.
        shelter.traceRays(commands, count, 1);

        // The shade reads and writes what this zeroed, from a dispatch.
        handOver(commands, Use::sBufferShaderReadWrite, Use::sBufferComputeReadWrite);
    }

    void VisibilityPass::recordSpriteEmitters(const VkCommandBuffer commands, const VisibilityInputs& inputs,
        const std::uint32_t count, GpuTimer* const timer) const
    {
        if (count == 0)
            return;

        const GpuZone timed(timer, commands, FrameZone::Emitters);

        const auto& emitters = *kernels().mSpriteEmitters;
        bind(commands, emitters);
        pushInputs(commands, emitters, inputs);
        emitters.traceRays(commands, count, 1);

        // Read by the trace and by the puffs' composite, both launches.
        handOver(commands, Use::sBufferShaderReadWrite, Use::sBufferShaderRead);
    }

    void VisibilityPass::record(VkCommandBuffer commands, const VisibilityInputs& inputs,
        const VisibilityVariant variant, const Shaders::VisibilityConstants& constants, GpuTimer* timer) const
    {
        assert(inputs.mChannels.getWidth() >= constants.mEyes.mWorld.mWidth
            && inputs.mChannels.getHeight() >= constants.mEyes.mWorld.mHeight);

        assert(inputs.mSubject.mScene != nullptr && inputs.mSubject.mMedia != nullptr
            && "a trace of no scene, or in no media");

        inputs.mFogVolume.begin(commands);

        const bool sunUp = Shaders::lights(constants.mSun);

        const TracePipeline<NoConstants>& scatter = scatterPipelineFor(variant);

        const VkExtent2D traced
            = inputs.mFogVolume.tracedFor(VkExtent2D{ constants.mEyes.mWorld.mWidth, constants.mEyes.mWorld.mHeight });
        const std::uint32_t columns = traced.width;
        const std::uint32_t rows = traced.height;

        // Each zone ends before the barrier after it, so a barrier's wait is no zone's time.
        {
            const GpuZone timed(timer, commands, FrameZone::Air);

            // Where each column's ray stops, before anything is drawn along it. One ray a
            // column, and the froxels of the column keep their draws short of the answer.
            const auto& depth = *kernels().mDepth;
            bind(commands, depth);
            pushInputs(commands, depth, inputs);

            depth.traceRays(commands, columns, rows);

            inputs.mFogVolume.depthTaken(commands);

            // The set stays pushed across both launches. Each is addressed through the same layout
            // at the same bind point, so what was pushed for the first is still bound for the
            // second — and pushing set zero again would be six descriptor writes for a pass that
            // reads a handful of images out of another set.
            bind(commands, scatter);

            scatter.traceRays(commands, columns, rows, Shaders::FOG_VOLUME_SLICES);
        }

        inputs.mFogVolume.scattered(commands);

        {
            const GpuZone timed(timer, commands, FrameZone::Column);

            // The integrate pass is a dispatch and reads what the launches wrote, so it is handed
            // the set again at its own bind point.
            const auto& integrate = *kernels().mIntegrate;
            bind(commands, integrate);
            pushInputs(commands, integrate, inputs);

            vkCmdDispatch(commands, groupsFor(columns, Shaders::FOG_COLUMN_WORKGROUP),
                groupsFor(rows, Shaders::FOG_COLUMN_WORKGROUP), 1);
        }

        inputs.mFogVolume.handOver(commands);

        // Each field's half in whole groups of its own (`fieldGroupsAcross`), for every stage.
        const std::uint32_t across
            = 2 * Shaders::fieldGroupsAcross(constants.mEyes.mWorld.mWidth, Shaders::TRACE_WORKGROUP_WIDTH);
        const std::uint32_t down = groupsFor(constants.mEyes.mWorld.mHeight, Shaders::TRACE_WORKGROUP_HEIGHT);

        assert(constants.mBounceRays <= Shaders::MAX_BOUNCE_RAYS
            && "a count of bounce rays `sampleFrame` should have held from nought to `MAX_BOUNCE_RAYS`");
        assert((constants.mBounceRays <= 1 || inputs.mChannels.holdsLandingsApart())
            && "a frame of several bounce rays into targets made for one: the profile's count "
               "(`Renderer::setBounceRays`) is the most a frame of the renderer asks");

        // One stage behind everything the one before wrote, a zone each (`sTraceStages`), pushed which
        // bounce ray it is: the stages before the bounce once, and the bounce and its landing once a
        // ray, each ray's pair over the list it appended (`StageConstants`).
        bool first = true;
        const auto recordStage = [&](const std::size_t at, const std::uint32_t ray) {
            if (!first)
                GBuffer::handToStage(commands);
            first = false;

            const Stage& stage = sTraceStages[at];
            const GpuZone timed(timer, commands, stage.mZone);
            if (stage.mRuns == Runs::ClassLists)
            {
                // **A kernel a class over its class's list**, each behind the one before, which wrote the same
                // images though not the same pixels, and only the classes the frame's tuple lists any tile under
                // (`stageClassOf`). A class's own kernel where it is made, and the frame's until then.
                const std::uint32_t kinds = variant.mRelief ? Shaders::STAGE_CLASS_RELIEF + 1
                    : variant.mMaps                         ? Shaders::STAGE_CLASS_MAPS + 1
                                                            : Shaders::STAGE_CLASS_PLAIN + 1;
                for (std::uint32_t kind = 0; kind < kinds; ++kind)
                {
                    if (kind > 0)
                        GBuffer::handToStage(commands);
                    const VisibilityVariant own = classTupleOf(variant, kind);
                    const ComputePipeline<Shaders::StageConstants>& kernel
                        = kernelOf(kernels().mStages[at], isMade(own) ? own : variant);
                    const std::uint32_t list = stage.mList + kind;
                    bind(commands, kernel);
                    pushInputs(commands, kernel, inputs);
                    kernel.push(commands, Shaders::StageConstants{ .mRay = ray, .mList = list });
                    dispatchOver(commands, inputs.mChannels, list);
                }
                return;
            }

            const ComputePipeline<Shaders::StageConstants>& kernel = kernelOf(kernels().mStages[at], variant);
            bind(commands, kernel);
            pushInputs(commands, kernel, inputs);
            kernel.push(commands, Shaders::StageConstants{ .mRay = ray, .mList = stage.mList });
            if (stage.mRuns == Runs::List)
                dispatchOver(
                    commands, inputs.mChannels, stage.mList + (static_cast<Kernel>(at) == Kernel::Landing ? ray : 0u));
            else
                vkCmdDispatch(commands, across, down, 1);
        };

        for (std::size_t at = 0; at < static_cast<std::size_t>(Kernel::Bounce); ++at)
        {
            if (!runsStage(static_cast<Kernel>(at), variant, sunUp))
                continue;
            recordStage(at, 0);

            // **This frame's lamp lists behind the direct stage**, whose rays they are made of: a tile a
            // workgroup, timed with the direct light whose draw they steer.
            if (static_cast<Kernel>(at) == Kernel::Direct)
            {
                GBuffer::handToStage(commands);
                const GpuZone timed(timer, commands, FrameZone::Direct);
                const ComputePipeline<NoConstants>& lists = *kernels().mLampLists;
                bind(commands, lists);
                pushInputs(commands, lists, inputs);
                vkCmdDispatch(commands, groupsFor(constants.mEyes.mWorld.mWidth, Shaders::LAMP_LIST_TILE),
                    groupsFor(constants.mEyes.mWorld.mHeight, Shaders::LAMP_LIST_TILE), 1);
            }
        }
        for (std::uint32_t ray = 0; ray < constants.mBounceRays; ++ray)
        {
            recordStage(static_cast<std::size_t>(Kernel::Bounce), ray);
            recordStage(static_cast<std::size_t>(Kernel::Landing), ray);
        }

        // **No bounce traced still takes a stage**, which writes the channels every pass after it reads.
        if (constants.mBounceRays == 0)
            recordStage(static_cast<std::size_t>(Kernel::Unbounced), 0);

        // The host's read of the count is ordered by whoever reads it: `renderFrame` records
        // `Buffer::orderForHostRead` after every pass that could add to it, and a picture's count
        // is read by nobody.
    }

    void VisibilityPass::recordSpriteComposite(const VkCommandBuffer commands, const VisibilityInputs& inputs,
        const Image& shown, const Shaders::Eyes& eyes, const VkExtent2D extent, GpuTimer* const timer) const
    {
        assert(extent.width <= shown.getWidth() && extent.height <= shown.getHeight()
            && "a picture larger than the image it is drawn into");

        // Its own zone and not the bin's `sprites`, so a report says what the march at the shown
        // extent costs apart from what binning the sprites over the traced one does.
        const GpuZone timed(timer, commands, FrameZone::Puffs);

        const auto& composite = *kernels().mSpriteComposite;
        bind(commands, composite);
        pushInputs(commands, composite, inputs, &shown);
        composite.push(commands,
            Shaders::PuffConstants{ .mShown = Shaders::Eyes{
                                        .mWorld = Shaders::cameraOnGrid(eyes.mWorld, extent.width, extent.height),
                                        .mArms = Shaders::cameraOnGrid(eyes.mArms, extent.width, extent.height),
                                    } });

        // One invocation a traced pixel, which composites the shown pixels over it —
        // `spritecomposite.rgen` says why.
        composite.traceRays(commands, eyes.mWorld.mWidth, eyes.mWorld.mHeight);
    }
}
