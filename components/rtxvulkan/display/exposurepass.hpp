#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/exposure.h>

namespace Rtx
{
    class Device;
    class GpuTimer;
    class Image;

    /// How bright the frame is, as the one number the display curve scales it by. Two dispatches,
    /// because the reduction has to see every pixel's bin before it can divide by the total. It
    /// measures the image the curve is about to map. Two buffers, because a picture inside the
    /// interface has no past (`getPictureExposure`).
    class ExposurePass
    {
    public:
        /// Whether a measured frame has an exposure to move from.
        enum class EyePast : std::uint8_t
        {
            Kept,
            Lost,
        };

        explicit ExposurePass(const Device& device);

        /// Measures `frame` and moves the answer toward it at a rate in seconds, where `getExposure`
        /// points: a pure function of the frame would turn every one-frame histogram excursion into
        /// one in the whole image.
        ///
        /// @param frame the finished frame in linear radiance, in `VK_IMAGE_LAYOUT_GENERAL`.
        /// @param elapsedSeconds how far the world's clock moved since the previous frame.
        /// @param past whether the eye moves from the exposure the frame before left, or takes what this frame
        ///        meters outright: the first frame, and any frame the renderer was told has no past.
        void record(VkCommandBuffer commands, const Image& frame, float elapsedSeconds, EyePast past, float bias,
            GpuTimer* timer) const;

        /// Holds the frame's exposure at `value` instead, measuring nothing — what a pixel test and
        /// a converged reference are built at. The frame's buffer either way, so the curve never
        /// learns which it got. Recorded ahead of the trace, which shows its glows at it.
        void recordFixed(VkCommandBuffer commands, float value, GpuTimer* timer) const;

        /// One float, written by whichever of the two calls above ran.
        const Buffer& getExposure() const { return mExposure; }

        /// One float holding one, which is what a picture inside the interface is mapped at. Its
        /// own buffer, or every local-map tile a cell arrives with would throw the frame's
        /// adaptation away and the brightness would step at every cell boundary.
        const Buffer& getPictureExposure() const { return mPicture; }

    private:
        PipelineLayout mHistogramLayout;
        ComputePipeline<Shaders::HistogramConstants> mHistogramPipeline;
        PipelineLayout mReduceLayout;
        ComputePipeline<Shaders::ExposureConstants> mReducePipeline;

        /// One `uint` per bin, cleared at the start of every measurement — a shader that cleared it
        /// would race with the workgroups already accumulating into it.
        Buffer mHistogram;

        /// The frame's, which every measurement reads before it writes.
        Buffer mExposure;

        /// Written once at the making and never again, so a picture costs no write and no barrier.
        Buffer mPicture;
    };
}
