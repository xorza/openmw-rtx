#include "exposurepass.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <span>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/shaders/shared/exposure.h>

namespace Rtx
{
    namespace
    {
        /// The frame and what Night-Eye added to it in, the histogram out.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::HISTOGRAM_BINDINGS> sHistogramBindings{
            computeBinding(Shaders::HISTOGRAM_BIND_SOURCE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::HISTOGRAM_BIND_BINS, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
            computeBinding(Shaders::HISTOGRAM_BIND_LIFT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
        };

        /// The histogram in, the one float out.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::EXPOSURE_BINDINGS> sReduceBindings
            = computeBindings<Shaders::EXPOSURE_BINDINGS>(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);

    }

    ExposurePass::ExposurePass(const Device& device)
        : mHistogramLayout(computeLayout<Shaders::HistogramConstants>(device, sHistogramBindings))
        , mHistogramPipeline(
              device, { .mLayout = mHistogramLayout, .mModule = "histogram.comp.spv", .mName = "histogram" })
        , mReduceLayout(computeLayout<Shaders::ExposureConstants>(device, sReduceBindings))
        , mReducePipeline(device, { .mLayout = mReduceLayout, .mModule = "exposure.comp.spv", .mName = "exposure" })
        , mHistogram(Buffer::deviceLocal(device.getMakers(), Shaders::EXPOSURE_BINS * sizeof(std::uint32_t),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "histogram"))
        // `TRANSFER_SRC` because the exposure is the whole of what this pass produces and so the
        // only thing a reader can check it by, as `BloomPass` says of its levels. Addressed, because the
        // trace reads either as `GpuTables::mShownExposure`.
        , mExposure(Buffer::deviceLocal(device.getMakers(), sizeof(float),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT
                  | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
              "exposure"))
        , mPicture(Buffer::deviceLocal(device.getMakers(), sizeof(float),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
                  | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
              "picture exposure"))
    {
        // **A day's, before any frame**: the pyramid's first halving and the trace's glows read what the
        // frame before ended on (`BloomPass::record`, `GpuTables::mShownExposure`), and the first
        // frame has none. A buffer nobody wrote is whatever the allocation held. And a picture's
        // one, written once beside it: video memory, as everything written once is.
        const float day = Shaders::EXPOSURE_DAY;
        const float picture = 1.0f;
        device.getPool().submitAndWait([&](VkCommandBuffer commands) {
            mExposure.updateInline(commands, Use::sBufferComputeReadWrite, std::as_bytes(std::span(&day, 1)));
            mPicture.updateInline(commands, Use::sBufferAnyRead, std::as_bytes(std::span(&picture, 1)));
        });
    }

    void ExposurePass::recordFixed(VkCommandBuffer commands, float value, GpuTimer* timer) const
    {
        const GpuZone timed(timer, commands, FrameZone::Exposure);

        // Four bytes, so an inline write into the command buffer rather than a staging copy —
        // ordered against the curve still reading the previous frame's exposure, because two
        // frames in flight share the one buffer, and against the reduction that reads it as well
        // as writes it. Ahead of the trace, whose stages and launches read it too (`GpuTables::mShownExposure`).
        mExposure.updateInline(commands, Use::sBufferShaderReadWrite, std::as_bytes(std::span(&value, 1)));
    }

    void ExposurePass::record(VkCommandBuffer commands, const Metering& what, GpuTimer* timer) const
    {
        const Image& frame = what.mFrame;
        assert(what.mLift.getWidth() >= what.mTracedWidth);
        assert(what.mLift.getHeight() >= what.mTracedHeight);

        const GpuZone timed(timer, commands, FrameZone::Exposure);

        // Two frames in flight share these buffers; the previous frame's readers and writers are all
        // behind the head barrier `CommandPool::begin` recorded, so the clear waits for nothing of
        // its own. Cleared here and not in a shader: the workgroups accumulate into it.
        mHistogram.clear(commands);
        mHistogram.transition(commands, Use::sBufferClearWrite, Use::sBufferComputeReadWrite);

        DescriptorWrites binning(mHistogramPipeline);
        binning.image(Shaders::HISTOGRAM_BIND_SOURCE, frame.describeStorage());
        binning.buffer(Shaders::HISTOGRAM_BIND_BINS, mHistogram.describe());
        binning.image(Shaders::HISTOGRAM_BIND_LIFT, what.mLift.describeStorage());

        const Shaders::HistogramConstants extent{
            .mWidth = frame.getWidth(),
            .mHeight = frame.getHeight(),
            .mTracedWidth = what.mTracedWidth,
            .mTracedHeight = what.mTracedHeight,
            .mFrame = what.mFrameNumber,
        };

        dispatch(commands, mHistogramPipeline, binning, extent,
            Groups::covering(extent.mWidth, extent.mHeight, Shaders::HISTOGRAM_WORKGROUP));

        // The reduction has to see every pixel's contribution before it divides by the total, which
        // is what this dispatch boundary is for.
        mHistogram.transition(commands, Use::sBufferComputeWrite, Use::sBufferComputeRead);

        DescriptorWrites reducing(mReducePipeline);
        reducing.buffer(Shaders::EXPOSURE_BIND_HISTOGRAM, mHistogram.describe());
        reducing.buffer(Shaders::EXPOSURE_BIND_EXPOSURE, mExposure.describe());

        const Shaders::ExposureConstants counted{
            .mPixels = frame.getWidth() * frame.getHeight(),
            .mElapsed = what.mElapsedSeconds,
            .mReset = what.mPast == EyePast::Lost ? 1u : 0u,
            .mBias = what.mBias,
        };

        // One group, because the reduction is over the bins and the bins are one workgroup's worth.
        dispatch(commands, mReducePipeline, reducing, counted, Groups{});

        // The curve reads what the reduction wrote.
        mExposure.transition(commands, Use::sBufferComputeWrite, Use::sBufferComputeRead);
    }
}
