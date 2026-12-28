#include "displaychain.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <span>
#include <variant>

#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/shaders/shared/tone.h>
#include <components/rtxvulkan/trace/spritetraces.hpp>
#include <components/rtxvulkan/trace/traceinputs.hpp>
#include <components/rtxvulkan/trace/tracerecording.hpp>

namespace Rtx
{
    namespace
    {
        /// The display pass's own description of the frame, on the picture's grid. The alpha
        /// carries the puffs' transmittance.
        ///
        /// The traced extent is the trace's camera's, not the channels' own size: a picture is
        /// traced into a chain grown to the largest one asked for, so a smaller picture fills a
        /// corner of its channels.
        ///
        /// @param look the frame's, or null for a picture inside the interface, which takes no glare,
        ///        no gamma and no dither: the interface draws it as it draws its own.
        Shaders::ToneConstants toneFor(const Shaders::VisibilityConstants& frame, const FrameLook* look,
            const SpriteTables& sprites, const VkDeviceAddress textureTexels, const VkDeviceAddress blueNoise,
            std::uint32_t width, std::uint32_t height)
        {
            const SunGlare fader = look != nullptr ? look->mGlare : SunGlare{};

            assert(sprites.mTileList != 0 && "a curve told no tiles to test the puffs by");
            assert(sprites.mPresence != 0 && "a curve told no tiles to test the puffs by");
            assert(textureTexels != 0 && "a curve told no texel counts to test the star sheet by");

            return Shaders::ToneConstants{
                .mSpriteTileList = sprites.mTileList,
                .mSpritePresence = sprites.mPresence,
                .mTextureTexels = textureTexels,
                .mBlueNoise = blueNoise,
                .mTracedWidth = frame.mEyes.mWorld.mWidth,
                .mTracedHeight = frame.mEyes.mWorld.mHeight,
                .mBackdrop = frame.mTransparentBackground == 0 ? Shaders::BACKDROP_STARS : Shaders::BACKDROP_INTERFACE,
                .mCamera = Shaders::cameraOnGrid(frame.mEyes.mWorld, width, height),
                .mStars = frame.mStars,
                .mGlareColour = fader.mFader.mColour,
                .mGlareAmount = fader.amountFor(frame),
                .mInverseGamma = look != nullptr ? look->mInverseGamma : 1.0f,
                .mFrame = frame.mFrame,
                // An HDR picture is dithered where it is written for the display, to whose ten bits its own
                // store's rounding is nothing.
                .mDitherStep
                = look != nullptr && look->mDither && look->mHeadroom <= 1.0f ? Shaders::TONE_DITHER_STEP : 0.0f,
                .mPuffs = sprites.mPuffs ? 1u : 0u,
                .mHeadroom = look != nullptr ? look->mHeadroom : 1.0f,
            };
        }
    }

    DisplayChain::DisplayChain(
        const Device& device, const TraceKernels& kernels, const TraceInputs& inputs, const SetLayout& textureLayout)
        : mDevice(device)
        , mKernels(kernels)
        , mInputs(inputs)
        , mBloom(device)
        , mExposure(device)
        , mSunGlare(device)
        , mTone(device, textureLayout)
    {
    }

    void DisplayChain::resize(const std::uint32_t width, const std::uint32_t height, const VkFormat target)
    {
        mBloom.resize(width, height);
        if (target == mLinesOver)
            return;
        mLines.emplace(mDevice, target);
        mLinesOver = target;
    }

    void DisplayChain::beginGlare(const VkCommandBuffer commands) const
    {
        mSunGlare.begin(commands);
    }

    void DisplayChain::recordFixedExposure(
        const VkCommandBuffer commands, const ExposureRule& exposure, GpuTimer* const timer) const
    {
        if (const auto* fixed = std::get_if<FixedExposure>(&exposure); fixed != nullptr)
            mExposure.recordFixed(commands, fixed->mScale, timer);
    }

    const Image& DisplayChain::record(const VkCommandBuffer commands, const Display& what)
    {
        const VisibilityInputs& inputs = what.mTrace.mInputs;
        assert(what.mShown.mImage.getWidth() >= what.mExtent.width
            && what.mShown.mImage.getHeight() >= what.mExtent.height);

        const FrameLook* const look = what.mFrame.has_value() ? &*what.mFrame : nullptr;
        GpuTimer* const timer = look != nullptr ? &look->mTimer : nullptr;

        // The puffs over the picture, at its own extent, and then the picture is what the lens
        // spreads and the curve maps. The bloom samples what this leaves, rather than loading it —
        // `BloomPass` binds the frame as a combined image sampler — so the scope after it names
        // both reads.
        const GBuffer& channels = inputs.mChannels;

        //
        // None in a frame no puff can be met in (`ToneConstants::mPuffs`). Never over the trace's own
        // frame, which a read back and the digest hold to as the trace's answer (`RendererProbe::readComposite`):
        // over a copy of it in the chain's canvas, since the composite writes only the pixels a puff
        // covers. The upscaler's image, which nothing reads back, takes them in place.
        const Image* shownImage = &what.mShown.mImage;
        const bool puffs = inputs.mSprites.mPuffs;
        const bool ontoCanvas = puffs && shownImage == &what.mTrace.mColour.mImage;
        const Image& canvas = what.mTrace.mCanvas.mImage;
        {
            // **One batch for the target and what it is drawn from.** The target is written whole
            // before anything reads it. The last frame may still be reading it, and the head barrier
            // `CommandPool::begin` recorded is what orders this image after it, so the discard
            // itself waits for nothing.
            Barriers opened(commands);
            what.mTarget.addTransition(opened, Use::sUndefined, Use::sComputeWrite);
            if (ontoCanvas)
            {
                shownImage->addTransition(opened, what.mShown.mLeftAs, Use::sCopyReadGeneral);
                canvas.addTransition(opened, what.mTrace.mCanvas.mLeftAs, Use::sCopyWrite);
            }
            else
                shownImage->addTransition(
                    opened, what.mShown.mLeftAs, puffs ? Use::sTraceReadWrite : Use::sComputeReadOrSample);
            opened.flush();
        }
        if (puffs)
        {
            if (ontoCanvas)
            {
                shownImage->copyTo(
                    commands, VK_IMAGE_LAYOUT_GENERAL, canvas, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, what.mExtent);
                canvas.transition(commands, Use::sCopyWrite, Use::sTraceReadWrite);
                shownImage = &canvas;
            }

            recordSpriteComposite(commands,
                PuffComposite{ .mKernels = mKernels,
                    .mInputs = mInputs,
                    .mTrace = inputs,
                    .mShown = *shownImage,
                    .mEyes = what.mSampled.mEyes,
                    .mExtent = what.mExtent,
                    .mTimer = timer });
            shownImage->transition(commands, Use::sTraceReadWrite, Use::sComputeReadOrSample);
        }
        const Image& shown = *shownImage;

        // Measured off the image the curve is about to map, which is the upscaled one wherever
        // something upscales — see `histogram.comp` for what measuring the other one costs. One
        // `mShown` feeds both, so the two cannot come apart. A picture is measured off nothing, or
        // the same armour would be a different brightness in two windows.
        const Buffer* exposure = &mExposure.getPictureExposure();
        if (look != nullptr)
        {
            if (std::holds_alternative<MeasuredExposure>(look->mExposure))
            {
                mExposure.record(commands,
                    ExposurePass::Metering{ .mFrame = shown,
                        .mLift = channels.get(Channel::Lift),
                        .mTracedWidth = what.mSampled.mEyes.mWorld.mWidth,
                        .mTracedHeight = what.mSampled.mEyes.mWorld.mHeight,
                        .mFrameNumber = what.mSampled.mFrame,
                        .mElapsedSeconds = look->mSeconds,
                        .mPast = mExposureStale ? ExposurePass::EyePast::Lost : ExposurePass::EyePast::Kept,
                        .mBias = look->mExposureBias },
                    timer);
                mExposureStale = false;
            }
            // A fixed one was written ahead of the trace (`recordFixedExposure`), and a held one is what the last
            // write left, which the head barrier `CommandPool::begin` records orders this frame's curve after.
            exposure = &mExposure.getExposure();
        }

        // What the lens will spread, built here and applied by the curve, weighed by the exposure
        // the curve maps this frame with, which the lines above settled. Nothing is written back
        // over the frame — `BloomPass` says why the trace's own answer has to reach `readComposite`
        // untouched.
        if (look != nullptr)
            mBloom.record(commands, shown, *exposure, timer);

        // What the eye saw of the sun's quad, eased at the query's own rate, which the curve lays
        // the glare fader over the picture by. Read after the trace and before the curve, on the
        // device: a frame's own count is a frame's own wash.
        const Buffer* share = &mSunGlare.getNoShare();
        if (look != nullptr)
        {
            mSunGlare.record(commands, look->mSeconds, mGlareStale, timer);
            mGlareStale = false;
            share = &mSunGlare.getShare();
        }

        const Shaders::ToneConstants constants = toneFor(what.mSampled, look, inputs.mSprites,
            inputs.mSubject.mScene.getTextureTexels(), mInputs.getBlueNoise(), what.mExtent.width, what.mExtent.height);
        const auto toneInto = [&](const Image& target, const Shaders::ToneConstants& into) {
            mTone.record(commands,
                Tone{
                    .mColour = shown,
                    .mExposure = *exposure,
                    .mSunGlare = *share,
                    .mBackdrop = channels.get(Channel::Backdrop),
                    .mSurface = channels.get(Channel::Surface),
                    .mBloom = look != nullptr ? mBloom.getPyramid() : nullptr,
                    .mTextures = inputs.mSubject.mScene.getTextures(),
                    .mTarget = target,
                    .mConstants = into,
                },
                timer);
        };

        toneInto(what.mTarget, constants);

        // **The curve run a second time, because a copy of the picture would carry its byte**, and
        // the byte is what the second store is there to escape: a summed frame's mean falls between
        // the byte's levels. Undithered, since sixteen bits round under anything measured against
        // them, and under white, which is all sixteen bits hold.
        if (look != nullptr && look->mDeep != nullptr)
        {
            Shaders::ToneConstants deep = constants;
            deep.mDitherStep = 0.0f;
            deep.mHeadroom = 1.0f;
            look->mDeep->transition(commands, Use::sUndefined, Use::sComputeWrite);
            toneInto(*look->mDeep, deep);
            look->mDeep->transition(commands, Use::sComputeWrite, what.mLeftAs);
        }

        if (look != nullptr)
            recordDebugLines(commands, what, *look);

        what.mTarget.transition(commands, Use::sComputeWrite, what.mLeftAs);
        return shown;
    }

    void DisplayChain::recordDebugLines(const VkCommandBuffer commands, const Display& what, const FrameLook& look)
    {
        const DebugLines& debug = look.mDebug;
        if (debug.empty())
            return;

        const GBuffer& channels = what.mTrace.mInputs.mChannels;

        // The lines first and the triangles after them, in the slot's own buffer: the frame
        // behind read its own slot's, so nothing here is written under a submit.
        const std::size_t count = debug.mLines.size() + debug.mTriangles.size();
        look.mDebugVertices.ensure(count * sizeof(DebugVertex));

        const std::span<std::byte> lent = look.mUploads.lend(look.mDebugVertices.get(), 0, count * sizeof(DebugVertex));
        const std::span<DebugVertex> written(reinterpret_cast<DebugVertex*>(lent.data()), count);
        std::copy(debug.mLines.begin(), debug.mLines.end(), written.begin());
        std::copy(debug.mTriangles.begin(), debug.mTriangles.end(),
            written.begin() + static_cast<std::ptrdiff_t>(debug.mLines.size()));

        // Drawn over what the curve wrote, and left where the curve left it, for the chain's last
        // transition to take it from.
        Image& target = what.mTarget;
        target.transition(commands, Use::sComputeWrite, Use::sColourAttachment);

        // `screenOf` divides by the distance ahead, which is the perspective divide.
        assert(what.mSampled.mEyes.mWorld.mOrthographic == 0 && "debug lines through a parallel projection");
        assert(mLines.has_value() && "debug lines before `resize` said what over");
        mLines->record(commands,
            Lines{
                .mTarget = target,
                .mSurface = channels.get(Channel::Surface),
                .mConstants = {
                    .mScreen = screenBasisOf(what.mSampled.mEyes.mWorld.mBasis),
                    .mExtent = Shaders::uvec2(what.mExtent.width, what.mExtent.height),
                    .mOrigin = what.mSampled.mOrigin,
                    .mNear = what.mSampled.mNear,
                    .mTraced = Shaders::uvec2(what.mSampled.mEyes.mWorld.mWidth, what.mSampled.mEyes.mWorld.mHeight),
                    .mInverseGamma = look.mInverseGamma,
                    .mFrame = what.mSampled.mFrame,
                },
                .mVertices = look.mDebugVertices.get(),
                .mLineCount = static_cast<std::uint32_t>(debug.mLines.size()),
                .mTriangleCount = static_cast<std::uint32_t>(debug.mTriangles.size()),
            },
            &look.mTimer);

        target.transition(commands, Use::sColourAttachment, Use::sComputeWrite);
    }
}
