#include "frametracer.hpp"

#include <cassert>
#include <cstddef>
#include <utility>

#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/frame/rendererfilter.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>

namespace Rtx
{
    FrameTracer::FrameTracer(const Device& device, const TracePasses& passes)
        : mDevice(device)
        , mChain(device, passes, sFrameSlots)
    {
    }

    FrameTracer::Shape FrameTracer::shapeOf(
        const VkExtent2D render, const VkExtent2D output, const RenderProfile& profile, const Upscaler& upscaler)
    {
        return Shape{
            .mChain = ChainShape{ .mExtent = render,
                .mRadiance = profile.mRadianceWidth,
                .mPast = TracePast::Kept,
                .mFilter = rendererFilterUnder(profile.mUpscale, upscaler.getInput()),
                .mMasks = upscaler.getMasks() },
            .mOutput = output,
            .mUpscale = profile.mUpscale,
            .mBounceRays = profile.mReconstruction.mSampling.mBounceRays,
        };
    }

    void FrameTracer::declare(const Shape& shape, const Upscaler& upscaler, std::vector<ArenaImage>& into)
    {
        TraceChain::declareShared(shape.mChain, shape.mBounceRays, into);
        if (upscales(shape.mUpscale))
            upscaler.declareShared(shape.mChain.mExtent, shape.mOutput, into);
    }

    VkDeviceSize FrameTracer::bytesAt(
        const Device& device, const Shape& shape, const Upscaler& upscaler, const std::span<const ArenaImage> declared)
    {
        VkDeviceSize bytes
            = TraceChain::bytesAt(device, shape.mChain) + ImageArena::bytesFor(device.getLogical(), declared);
        if (upscales(shape.mUpscale))
            bytes += upscaler.bytesAt(shape.mChain.mExtent, shape.mOutput);
        return bytes;
    }

    FrameTracer::Moves FrameTracer::movesTo(
        const Shape& shape, const std::vector<ArenaImage>& declared, const Upscaler& upscaler) const
    {
        const auto differ
            = [](const VkExtent2D a, const VkExtent2D b) { return a.width != b.width || a.height != b.height; };
        return Moves{
            .mRenderExtent = differ(shape.mChain.mExtent, mShape.mChain.mExtent),
            .mOutputExtent = differ(shape.mOutput, mShape.mOutput),
            .mTrace = mChain.isBuilt() && shape.mChain != mChain.getShape(),
            .mUpscaler
            = upscaler.isBuilt() && !(upscales(shape.mUpscale) && upscaler.isAt(shape.mChain.mExtent, shape.mOutput)),
            .mArena = declared != mDeclared,
        };
    }

    void FrameTracer::release(const Moves& moves, Upscaler& upscaler)
    {
        if (moves.mTrace)
            mChain.release();
        if (moves.mUpscaler)
            upscaler.release();
        if (moves.mArena)
            mArena = ImageArena();
    }

    void FrameTracer::resize(
        const Moves& moves, const Shape& shape, std::vector<ArenaImage>&& declared, Upscaler& upscaler)
    {
        mShape = shape;
        // What the chain and the upscaler stand at is in the declarations, so neither is made
        // again under an arena that stays.
        if (!moves.mArena)
        {
            assert(!moves.mTrace);
            assert(!moves.mUpscaler);
            return;
        }

        mArena = ImageArena(mDevice.getMakers(), declared);
        mDeclared = std::move(declared);
        const std::size_t chained = TraceChain::getSharedCount(shape.mChain.mFilter);
        mChain.resize(shape.mChain, ArenaRun(mArena, 0, chained));

        // An upscaler a mode turned off keeps nothing but its pipelines: its images went with the
        // mode, as `release` let them go.
        if (upscales(shape.mUpscale))
            upscaler.resize(shape.mUpscale, shape.mChain.mExtent, shape.mOutput,
                ArenaRun(mArena, chained, upscaler.getSharedCount()));
    }
}
