#pragma once

#include <cstdint>
#include <optional>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/debuglines.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/sunglare.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/growablebuffer.hpp>

#include "bloompass.hpp"
#include "exposurepass.hpp"
#include "linepass.hpp"
#include "sunglarepass.hpp"
#include "tonepass.hpp"

namespace Rtx
{
    class Buffer;
    class Device;
    class GBuffer;
    class GpuTimer;
    class Image;
    class Uploads;
    class TraceInputs;
    class TraceKernels;
    struct TraceResult;

    /// What a frame asks of the display chain beyond what a picture inside the interface does:
    /// a picture has no lens, no eye of its own, no share of the sun, no lines over it and no
    /// timer, and cannot be handed any of them. Nothing here is held.
    struct FrameLook
    {
        /// How the eye scales the frame: adapted off the shown frame at its own rate, and taken outright from
        /// the frame after `loseEye`, or fixed at a scale, or held at the one the frame before ended on. A picture is
        /// measured off nothing, which `ExposurePass::getPictureExposure` says is a buffer of its own.
        ExposureRule mExposure;

        /// What a measured eye's scale is offset by, `WorldOptions::mExposureBias`.
        float mExposureBias;

        /// How far the world's clock moved since the frame before, which the eye and the glare both ease
        /// over (`FrameOptions::mWorldSinceLast`).
        float mSeconds;

        /// The sun glare fader, laid over the sun's share, which eases at the query's own rate.
        SunGlare mGlare;

        /// One over the player's gamma, `ToneConstants::mInverseGamma`.
        float mInverseGamma;

        /// The brightest the display shows over white, `ToneConstants::mHeadroom`: one for an SDR target.
        float mHeadroom;

        /// Whether the curve dithers its store, `RenderProfile::mDither`.
        bool mDither;

        /// Where the curve writes the frame a second time at sixteen bits a channel, undithered
        /// and without the lines, left as `Display::mLeftAs` leaves the picture; or null. A summed
        /// frame's, `PresentTarget::beginPicture`.
        Image* mDeep;

        /// The debug modes' lines and triangles over the picture, and the slot's own buffer they
        /// are drawn from: the frame behind read its own slot's, so nothing here is written under
        /// a submit.
        DebugLines mDebug;
        GrowableBuffer& mDebugVertices;

        /// What writes `mDebugVertices`, ordered and deferred ahead of the frame's submit by the
        /// caller.
        Uploads& mUploads;

        GpuTimer& mTimer;
    };

    /// What one picture asks of the display chain: a frame, or a picture inside the interface,
    /// which is the same list with no `FrameLook`. Nothing here is held.
    struct Display
    {
        /// What the trace bound and the sprite tile list it read.
        const TraceResult& mTrace;

        /// The frame as it will be shown: the puffs go over it and the curve maps it. The
        /// upscaler's output where one runs, the trace's own composite where none does, and a
        /// picture's own colour inside the interface.
        HandedImage mShown;

        /// How much of the shown frame the picture is, from its corner: the whole of a frame's,
        /// and a picture's own size inside an image that may be larger. The curve encodes as much
        /// of `mTarget` from its corner.
        VkExtent2D mExtent{};

        /// The camera the trace sampled, which the curve and the lines are told.
        const Shaders::VisibilityConstants& mSampled;

        /// What the curve writes into, at least `mExtent` large. Its contents are discarded, because
        /// the curve rewrites it whole.
        Image& mTarget;

        /// What `mTarget` is left as, for whoever uses it next: where the owner's image rests
        /// between its users (`PresentTarget::sResting`), or a copy's read.
        const ImageUse& mLeftAs;

        /// Nothing for a picture inside the interface, which is a diagram: measured off nothing,
        /// mapped with no glare, spread by no lens, and not timed.
        std::optional<FrameLook> mFrame{};
    };

    /// What comes after the trace and the upscaler: the puffs over the picture, the lens, the eye,
    /// the sun's share, the curve and the lines over the result. One chain for the frame and for
    /// every picture inside the interface, which differ in what they ask of it and in nothing
    /// else, so what happens between a finished trace and a target cannot be told two ways.
    class DisplayChain
    {
    public:
        /// @param textureLayout the scene's bindless textures, which the curve samples the star
        ///        sheet out of.
        DisplayChain(const Device& device, const TraceKernels& kernels, const TraceInputs& inputs,
            const SetLayout& textureLayout);

        /// The lens over `width` by `height`, which is what the frame is by the time the curve
        /// maps it: the upscaler's output where one runs and the trace's own extent where none
        /// does. A pyramid built at the other extent is a bloom at the wrong scale. And the lines over
        /// targets made in `target`, with no frame in flight where that is another format than before.
        void resize(std::uint32_t width, std::uint32_t height, VkFormat target);

        /// Lets what `resize` built go, until the next one.
        void release() { mBloom.release(); }

        /// What `resize` to this extent builds, in the device's memory.
        static VkDeviceSize bytesAt(const Device& device, std::uint32_t width, std::uint32_t height)
        {
            return BloomPass::bytesAt(device, width, height);
        }

        /// The glare fader's query starts the frame at nothing, ahead of the trace that counts.
        void beginGlare(VkCommandBuffer commands) const;

        /// The two counts the eye's launch adds to, `SunGlarePass::getCounts`.
        const Buffer& getGlareCounts() const { return mSunGlare.getCounts(); }

        /// What the frame is shown at, ahead of the trace, where `exposure` fixes it (`ExposurePass::recordFixed`): the
        /// trace shows its glows at the exposure the frame is shown at (`shownWhiteAt`), and a measured or held one is
        /// the frame before's already.
        void recordFixedExposure(VkCommandBuffer commands, const ExposureRule& exposure, GpuTimer* timer) const;

        /// What the frame before was shown at (`ExposurePass::getExposure`), which this frame's curve
        /// writes over after the trace where it measures: what the denoiser holds a firefly's sample against,
        /// and what the trace shows its glows at. A picture's, one, for a picture inside the interface.
        const Buffer& getFrameExposure() const { return mExposure.getExposure(); }
        const Buffer& getPictureExposure() const { return mExposure.getPictureExposure(); }

        /// Says the measured exposure and the glare's eased share are worthless, each until the next
        /// frame that eases it: the share eases on every frame, and the exposure only on a frame
        /// that measures. `FramePast::mEyeLost`, and the one route by which the eye hears it.
        void loseEye() { mExposureStale = mGlareStale = true; }

        /// Says the measured exposure alone is worthless, the glare's share kept: `FramePast::mExposureLost`.
        void loseExposure() { mExposureStale = true; }

        /// Records everything from the puffs to the target, and leaves `what.mTarget` as
        /// `what.mLeftAs`. Hands back what the curve mapped: the shown frame with the puffs over it,
        /// in linear radiance, left in `GENERAL` for a read back once the frame has run.
        const Image& record(VkCommandBuffer commands, const Display& what);

    private:
        /// Draws `look.mDebug` over the target after the curve, from the slot's own vertex
        /// buffer, depth-tested against the channels. Nothing at all for a frame with none,
        /// which is nearly every frame.
        void recordDebugLines(VkCommandBuffer commands, const Display& what, const FrameLook& look);

        const Device& mDevice;
        const TraceKernels& mKernels;
        const TraceInputs& mInputs;

        BloomPass mBloom;
        ExposurePass mExposure;

        /// How much of the sun's quad the frame's rays could see, eased, which the frame's curve
        /// lays the glare fader over the picture by.
        SunGlarePass mSunGlare;
        TonePass mTone;

        /// The debug modes' lines and triangles, over the picture and under the interface, and the
        /// format of the target they were made for.
        VkFormat mLinesOver = VK_FORMAT_UNDEFINED;
        std::optional<LinePass> mLines;

        /// Set by `loseEye` and each spent by the next record that eases its history.
        bool mExposureStale = false;
        bool mGlareStale = false;
    };
}
