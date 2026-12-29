#include "fogvolume.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <components/rtx/common/tableshapes.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/storageformat.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/fognoise.hpp>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/tracepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/fogvolume.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

#include "tracekernels.hpp"

namespace Rtx
{
    FogTile::FogTile(const Device& device, const FogField noise)
        : mField(MemoryUse::Essential, device.getMakers(),
              ImageDescription{ .mWidth = Shaders::FOG_FIELD_SIZE,
                  .mHeight = Shaders::FOG_FIELD_SIZE,
                  .mFormat = VK_FORMAT_R8G8_UNORM,
                  .mUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                  .mMipLevels = Shaders::FOG_FIELD_LEVELS,
                  .mDepth = Shaders::FOG_FIELD_SIZE },
              "fog field")
        , mSampler(makeContentSampler(device.getGraveyard(), "fog field"))
    {
        describe(device, noise);
    }

    void FogTile::describe(const Device& device, const FogField noise)
    {
        // Every level uploaded rather than halved from the one above, because each is stretched
        // back to one spread (`sFogNoise`). Seventy-three kilobytes, once.
        std::vector<VkBufferImageCopy> regions;
        regions.reserve(Shaders::FOG_FIELD_LEVELS);
        for (std::uint32_t level = 0; level < Shaders::FOG_FIELD_LEVELS; ++level)
        {
            assert(mField.getWidthAt(level) == fogFieldSideAt(level));
            assert(mField.getHeightAt(level) == fogFieldSideAt(level));
            assert(mField.getDepthAt(level) == fogFieldSideAt(level));
            regions.push_back(wholeLevel(fogFieldOffsetAt(level), level,
                VkExtent3D{ mField.getWidthAt(level), mField.getHeightAt(level), mField.getDepthAt(level) }));
        }

        Batch batch(device.getPool());
        uploadImage(batch, mField, std::as_bytes(noise), regions);
        batch.flush();
    }

    namespace
    {
        /// Half floats, because nothing here holds a quantity that grows and nothing sums these:
        /// the sun's is a product of transmittances, and the integrated pair is bounded by the
        /// transmittance beside it.
        constexpr VkFormat sFormat = toVulkanFormat(FOG_VOLUME_FORMAT);

        /// What the scatter pass's two answers are kept in, which the next frame's reads back into
        /// its own blend: `FOG_HISTORY_FORMAT` says why a half is a history only rounded at random.
        constexpr VkFormat sHistoryFormat = toVulkanFormat(FOG_HISTORY_FORMAT);
        static_assert(!Shaders::mayRoundTowardNought(FOG_HISTORY_FORMAT) || Shaders::FOG_HISTORY_ROUNDED_AT_RANDOM,
            "a history read back into its own blend is stored where a store may round toward nought");

        /// The same for the eye's own lamp answer (`FogVolume::mEyeSeeing`).
        constexpr VkFormat sEyeSeeingFormat = toVulkanFormat(FOG_EYE_SEEING_FORMAT);
        static_assert(!Shaders::mayRoundTowardNought(FOG_EYE_SEEING_FORMAT) || Shaders::FOG_HISTORY_ROUNDED_AT_RANDOM,
            "a history read back into its own blend is stored where a store may round toward nought");

        /// `TRANSFER_DST` because the constructor empties every one of these, which is what a
        /// history read before anything has written it needs and what an image made over a departed
        /// cell's memory has no other way of getting.
        constexpr VkImageUsageFlags sUsage
            = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

        /// What the set holds, which `shaders/fogvolume.h` states for this side and the shaders
        /// that declare the same slots.
        constexpr std::uint32_t sBindings = Shaders::FOG_BINDING_COUNT;

        constexpr std::uint32_t sSampled = Shaders::FOG_SAMPLED_COUNT;

        constexpr bool sampledAt(std::uint32_t binding)
        {
            return binding < sSampled;
        }

        std::uint32_t columnsFor(std::uint32_t pixels)
        {
            return groupsFor(pixels, Shaders::FOG_VOLUME_SCALE);
        }

        /// The volume's images, in the order `FogVolume` declares them.
        enum class FogImage : std::uint8_t
        {
            Scatter0,
            Scatter1,
            Sunward0,
            Sunward1,
            EyeSeeing0,
            EyeSeeing1,
            Lamps,
            Air,
            AirSunward,
            Slice,
            SliceSunward,
            Seeing,
            ColumnDepth,
            ColumnMoons,
        };

        /// What each image is but its grid, which is the volume's: one table for what the
        /// constructor makes and what `FogVolume::bytesAt` measures.
        struct FogImageKind
        {
            VkFormat mFormat;
            VkImageUsageFlags mUsage;
            std::uint32_t mSlices;
            std::string_view mName;
        };

        constexpr VkImageUsageFlags sColumnUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

        /// The point pair's one image where the past is dropped: the scatter writes it, and
        /// samples it through the history's binding too, which a trace with no past never reads but
        /// which the binding states.
        constexpr ImageUse sWriteAndSample{ VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };

        constexpr std::array<FogImageKind, static_cast<std::size_t>(FogImage::ColumnMoons) + 1> sFogImages{ {
            { sHistoryFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog scatter 0" },
            { sHistoryFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog scatter 1" },
            { sHistoryFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog sunward 0" },
            { sHistoryFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog sunward 1" },
            { sEyeSeeingFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog eye seeing 0" },
            { sEyeSeeingFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog eye seeing 1" },
            { sFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog lamps" },
            { sFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog air" },
            { toVulkanFormat(FOG_SUNWARD_FORMAT), sUsage, Shaders::FOG_VOLUME_SLICES, "fog air sunward" },
            { sFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog slice" },
            { toVulkanFormat(FOG_SUNWARD_FORMAT), sUsage, Shaders::FOG_VOLUME_SLICES, "fog slice sunward" },
            { sFormat, sUsage, Shaders::FOG_VOLUME_SLICES, "fog seeing" },
            { toVulkanFormat(FOG_DEPTH_FORMAT), sColumnUsage, 1, "fog column depth" },
            { toVulkanFormat(FOG_MOONS_FORMAT), sColumnUsage, Shaders::MOON_COUNT, "fog column moons" },
        } };

        static_assert(std::ranges::none_of(sFogImages, [](const FogImageKind& kind) { return kind.mName.empty(); }),
            "a fog image the table did not fill");

        const FogImageKind& kindOf(const FogImage image)
        {
            return sFogImages[static_cast<std::size_t>(image)];
        }

        ImageDescription descriptionOf(const FogImage image, const std::uint32_t columns, const std::uint32_t rows)
        {
            const FogImageKind& kind = kindOf(image);
            return ImageDescription{ .mWidth = columns,
                .mHeight = rows,
                .mFormat = kind.mFormat,
                .mUsage = kind.mUsage,
                .mDepth = kind.mSlices };
        }

        Image makeFogImage(
            const Device& device, const FogImage image, const std::uint32_t columns, const std::uint32_t rows)
        {
            return Image(
                MemoryUse::Frame, device.getMakers(), descriptionOf(image, columns, rows), kindOf(image).mName);
        }

        /// Sampled where a pass reads and storage where it writes. One image is named twice wherever
        /// both happen, because Vulkan has no one descriptor that is both. One table serves the
        /// layout and the pool that holds two sets of it.
        constexpr std::array<VkDescriptorSetLayoutBinding, sBindings> sLayoutBindings = [] {
            std::array<VkDescriptorSetLayoutBinding, sBindings> bindings{};
            for (std::uint32_t binding = 0; binding < bindings.size(); ++binding)
                bindings[binding] = VkDescriptorSetLayoutBinding{ binding,
                    sampledAt(binding) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                    1,
                    // The volume writes these as a dispatch, and the trace samples them.
                    VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr };

            return bindings;
        }();
    }

    SetLayout FogVolume::describeLayout(const Device& device)
    {
        return makeSetLayout(device.getGraveyard(), sLayoutBindings);
    }

    VkDeviceSize FogVolume::bytesAt(
        const Device& device, const std::uint32_t width, const std::uint32_t height, const TracePast past)
    {
        VkDeviceSize bytes = 0;
        for (std::size_t at = 0; at < sFogImages.size(); ++at)
        {
            const auto image = static_cast<FogImage>(at);
            if (past == TracePast::Dropped
                && (image == FogImage::Scatter1 || image == FogImage::Sunward1 || image == FogImage::EyeSeeing1))
                continue;
            bytes += Image::bytesFor(device.getLogical(), descriptionOf(image, columnsFor(width), columnsFor(height)));
        }
        return bytes;
    }

    VkExtent2D FogVolume::tracedFor(const VkExtent2D pixels) const
    {
        return VkExtent2D{ std::min(mColumns, columnsFor(pixels.width) + 2),
            std::min(mRows, columnsFor(pixels.height) + 2) };
    }

    FogVolume::FogVolume(const Device& device, const SetLayout& layout, const std::uint32_t width,
        const std::uint32_t height, const TracePast past)
        : mColumns(columnsFor(width))
        , mRows(columnsFor(height))
        , mPast(past)
        , mScatter{ makeFogImage(device, FogImage::Scatter0, mColumns, mRows),
            past == TracePast::Kept ? makeFogImage(device, FogImage::Scatter1, mColumns, mRows) : Image() }
        , mSunward{ makeFogImage(device, FogImage::Sunward0, mColumns, mRows),
            past == TracePast::Kept ? makeFogImage(device, FogImage::Sunward1, mColumns, mRows) : Image() }
        , mEyeSeeing{ makeFogImage(device, FogImage::EyeSeeing0, mColumns, mRows),
            past == TracePast::Kept ? makeFogImage(device, FogImage::EyeSeeing1, mColumns, mRows) : Image() }
        , mLamps(makeFogImage(device, FogImage::Lamps, mColumns, mRows))
        , mAir(makeFogImage(device, FogImage::Air, mColumns, mRows))
        , mAirSunward(makeFogImage(device, FogImage::AirSunward, mColumns, mRows))
        , mSlice(makeFogImage(device, FogImage::Slice, mColumns, mRows))
        , mSliceSunward(makeFogImage(device, FogImage::SliceSunward, mColumns, mRows))
        , mSeeing(makeFogImage(device, FogImage::Seeing, mColumns, mRows))
        , mColumnDepth(makeFogImage(device, FogImage::ColumnDepth, mColumns, mRows))
        , mColumnMoons(makeFogImage(device, FogImage::ColumnMoons, mColumns, mRows))
        , mSampler(makeTargetSampler(device.getGraveyard(), "fog volume"))
        , mSets(device.getGraveyard(), sLayoutBindings, layout.get(), sParities)
    {
        // Sampled from `GENERAL` rather than moved to a read-only layout, for the reason
        // `BloomPass` gives: these are written as storage images and read as sampled ones a
        // dispatch apart, and `GENERAL` is the one layout both accesses are legal from.
        for (std::size_t parity = 0; parity < sParities; ++parity)
        {
            const std::size_t written = parity;
            const std::size_t history = 1 - parity;

            std::array<const Image*, sBindings> named{};
            named[Shaders::BIND_FOG_WAS_SCATTER] = &pointOf(mScatter, history);
            named[Shaders::BIND_FOG_WAS_SUNWARD] = &pointOf(mSunward, history);
            named[Shaders::BIND_FOG_WAS_EYE_SEEING] = &pointOf(mEyeSeeing, history);
            named[Shaders::BIND_FOG_SCATTER] = &pointOf(mScatter, written);
            named[Shaders::BIND_FOG_SUNWARD] = &pointOf(mSunward, written);
            named[Shaders::BIND_FOG_EYE_SEEING] = &pointOf(mEyeSeeing, written);
            named[Shaders::BIND_FOG_LAMPS] = &mLamps;
            named[Shaders::BIND_FOG_AIR] = &mAir;
            named[Shaders::BIND_FOG_AIR_SUNWARD] = &mAirSunward;
            named[Shaders::BIND_FOG_SLICE] = &mSlice;
            named[Shaders::BIND_FOG_SLICE_SUNWARD] = &mSliceSunward;
            named[Shaders::BIND_FOG_SEEING] = &mSeeing;
            named[Shaders::BIND_FOG_SCATTER_TARGET] = &pointOf(mScatter, written);
            named[Shaders::BIND_FOG_SUNWARD_TARGET] = &pointOf(mSunward, written);
            named[Shaders::BIND_FOG_EYE_SEEING_TARGET] = &pointOf(mEyeSeeing, written);
            named[Shaders::BIND_FOG_LAMPS_TARGET] = &mLamps;
            named[Shaders::BIND_FOG_AIR_TARGET] = &mAir;
            named[Shaders::BIND_FOG_AIR_SUNWARD_TARGET] = &mAirSunward;
            named[Shaders::BIND_FOG_SLICE_TARGET] = &mSlice;
            named[Shaders::BIND_FOG_SLICE_SUNWARD_TARGET] = &mSliceSunward;
            named[Shaders::BIND_FOG_SEEING_TARGET] = &mSeeing;
            named[Shaders::BIND_FOG_COLUMN_DEPTH] = &mColumnDepth;
            named[Shaders::BIND_FOG_COLUMN_MOONS] = &mColumnMoons;

            DescriptorWrites writes(layout, mSets.get(parity));
            for (std::uint32_t binding = 0; binding < sBindings; ++binding)
                if (sampledAt(binding))
                    writes.image(binding, named[binding]->describeSampled(mSampler.get()));
                else
                    writes.image(binding, named[binding]->describeStorage());

            updateSets(device.getLogical(), writes.get());
        }

        // Emptied and in `GENERAL` from the moment they exist: `begin` does not discard the point
        // pair, so the first frame reads a history nothing has written, and over a suballocator's
        // range that is a departed image's bits rather than the driver's zeroed pages.
        device.getPool().submitAndWait([&](VkCommandBuffer commands) {
            constexpr VkClearColorValue nothing{ .float32 = { 0.0f, 0.0f, 0.0f, 0.0f } };

            for (const Image* image :
                { mScatter.data(), &mScatter[1], mSunward.data(), &mSunward[1], mEyeSeeing.data(), &mEyeSeeing[1],
                    &mLamps, &mAir, &mAirSunward, &mSlice, &mSliceSunward, &mSeeing, &mColumnDepth, &mColumnMoons })
                if (!image->isEmpty())
                    image->clear(commands, Use::sUndefined, nothing, Use::sAnyGeneral);
        });
    }

    void FogVolume::record(const VkCommandBuffer commands, const Passes& passes) const
    {
        if ((passes.mAir & (Shaders::AIR_SCATTERS | Shaders::AIR_LIGHTS)) == 0)
            return;

        const std::size_t written = mNow;
        const VkExtent2D traced = tracedFor(passes.mPixels);

        {
            // Discarded, because every texel of it is written before any is read; the other half of the pair is
            // this frame's history and survives. The last frame's readers, and the dispatch that wrote the history,
            // are behind the head barrier `CommandPool::begin` recorded, which is why the history takes no barrier
            // of its own: it rests in `GENERAL`, and the head barrier made the write visible to every read after it.
            Barriers barriers(commands);
            const ImageUse point = mPast == TracePast::Kept ? Use::sComputeWrite : sWriteAndSample;
            for (const Image* image :
                { &pointOf(mScatter, written), &pointOf(mSunward, written), &pointOf(mEyeSeeing, written) })
                image->addTransition(barriers, Use::sUndefined, point);
            for (const Image* image :
                { &mLamps, &mColumnDepth, &mColumnMoons, &mAir, &mAirSunward, &mSlice, &mSliceSunward, &mSeeing })
                image->addTransition(barriers, Use::sUndefined, Use::sComputeWrite);
            barriers.flush();
        }

        // Each zone ends before the barrier after it, so a barrier's wait is no zone's time.
        {
            const GpuZone timed(passes.mTimer, commands, FrameZone::Air);

            // Where each column's ray stops, before anything is drawn along it. One ray a column, and the froxels
            // of the column keep their draws short of the answer.
            bind(commands, passes.mKernels.fogDepth());
            const Groups columns = Groups::covering(
                traced.width, traced.height, Shaders::TRACE_WORKGROUP_WIDTH, Shaders::TRACE_WORKGROUP_HEIGHT);
            vkCmdDispatch(commands, columns.mX, columns.mY, columns.mZ);

            {
                // The depth is loaded by the scatter and the integrate dispatches and by the sprites' composite, a
                // launch, so the one hand-over names both stages; the moons by the scatter alone.
                Barriers barriers(commands);
                mColumnDepth.addTransition(barriers, Use::sComputeWrite, Use::sShaderStorageRead);
                mColumnMoons.addTransition(barriers, Use::sComputeWrite, Use::sComputeRead);
                barriers.flush();
            }

            bind(commands, passes.mKernels.fogScatter(passes.mTuple));
            const Groups blocks = Groups::covering(traced.width, traced.height, Shaders::FOG_BLOCK_COLUMNS);
            vkCmdDispatch(
                commands, blocks.mX, blocks.mY, groupsFor(Shaders::FOG_VOLUME_SLICES, Shaders::FOG_BLOCK_SLICES));
        }

        {
            // `GENERAL` to `GENERAL`, so what this orders is the writes against the reads and nothing
            // else. Against the trace as well as the integrate pass, because a puff of smoke reads what
            // the lamps deliver at a point (`puffLight`).
            Barriers barriers(commands);
            for (const Image* image :
                { &pointOf(mScatter, written), &pointOf(mSunward, written), &pointOf(mEyeSeeing, written), &mLamps })
                image->addTransition(barriers, Use::sComputeWrite, Use::sShaderSample);
            barriers.flush();
        }

        {
            const GpuZone timed(passes.mTimer, commands, FrameZone::Column);

            const ComputePipeline<Shaders::StageConstants>& integrate = passes.mKernels.fogIntegrate();
            bind(commands, integrate);
            vkCmdDispatch(commands, groupsFor(traced.width, Shaders::FOG_COLUMN_WORKGROUP),
                groupsFor(traced.height, Shaders::FOG_COLUMN_WORKGROUP), 1);
        }

        // The dispatch that wrote the accumulation, the slices and the averaged seeing, against the trace.
        Barriers barriers(commands);
        for (const Image* image : { &mAir, &mAirSunward, &mSlice, &mSliceSunward, &mSeeing })
            image->addTransition(barriers, Use::sComputeWrite, Use::sShaderSample);
        barriers.flush();
    }
}
