#include "nullrenderer.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>

#include <components/rtx/frame/upscale.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/shaders/gbuffer.h>

#include "framereport.hpp"
#include "rendereroptions.hpp"

namespace Rtx
{
    NullRenderer::NullRenderer(const RendererOptions& options)
        : mDevice(options.mRun.mMemoryBudget.value_or(sCapBytes))
        , mProfile(options.mRun.mProfile)
        , mExtents(extentsFor(options.mWidth, options.mHeight, options.mRun.mProfile.mUpscale))
    {
        // FSR whatever was asked: a renderer with no device offers no DLSS (`getUpscalers`).
        mProfile.mUpscaler = UpscalerChoice::Fsr;
    }

    bool NullRenderer::holds(const SceneSlot slot) const
    {
        return slot.isWorld() || (slot.getViewIndex() < mViews.size() && mViews.isLive(ViewRow(slot.getViewIndex())));
    }

    SceneHeld& NullRenderer::heldAt(const SceneSlot slot)
    {
        assert(holds(slot) && "a view scene that was never made or was dropped");
        return slot.isWorld() ? mWorld : mViews.at(ViewRow(slot.getViewIndex()));
    }

    const SceneHeld& NullRenderer::heldAt(const SceneSlot slot) const
    {
        assert(holds(slot) && "a view scene that was never made or was dropped");
        return slot.isWorld() ? mWorld : mViews.at(ViewRow(slot.getViewIndex()));
    }

    void NullRenderer::standScene(const SceneSlot slot, const SceneDesc& scene)
    {
        mDevice.forgetScene(slot);
        heldAt(slot) = SceneHeld{ .mIdentity = scene.getIdentity(),
            .mStructureRevision = scene.getStructureRevision(),
            .mOrigin = scene.getOrigin() };
        mOpen = mOpen || slot.isWorld();
    }

    DeviceEpoch NullRenderer::handOver(
        const SceneSlot slot, const SceneDesc& scene, const std::span<const ResidencyOp> ops)
    {
        assert(heldAt(slot).mIdentity == scene.getIdentity() && "a scene handed over that the slot was not built from");
        heldAt(slot).mStructureRevision = scene.getStructureRevision();
        heldAt(slot).mOrigin = scene.getOrigin();
        mOpen = mOpen || slot.isWorld();
        return mDevice.handOver(slot, scene, ops);
    }

    SceneHeld NullRenderer::describeHeld(const SceneSlot slot) const
    {
        return heldAt(slot);
    }

    SceneSlot NullRenderer::addViewScene()
    {
        return SceneSlot::view(mViews.take(SceneHeld{}).at());
    }

    void NullRenderer::dropViewScene(const SceneSlot slot)
    {
        assert(!slot.isWorld() && "a view scene dropped that is not held");
        assert(holds(slot) && "a view scene dropped that is not held");
        mDevice.forgetScene(slot);
        mViews.free(ViewRow(slot.getViewIndex()));
    }

    NullRenderer::GuiTexture& NullRenderer::textureAt(const GuiSlot slot)
    {
        assert(!slot.isNone() && "a gui texture nothing names");
        assert(mGuiTextures.isLive(GuiTextureRow(slot.at())) && "a gui texture that was never made or was dropped");
        return mGuiTextures.at(GuiTextureRow(slot.at()));
    }

    bool NullRenderer::traceGuiTexture(const GuiSlot texture, [[maybe_unused]] const SceneSlot scene,
        const Viewpoint& view, const GuiTraceOptions& options)
    {
        assert(holds(scene) && "a picture of a scene that is not held");
        GuiTexture& traced = textureAt(texture);
        if (view.mEyes.mWorld.mWidth == 0 || view.mEyes.mWorld.mHeight == 0)
            return false;

        traced.mCopied = traced.mCopied || options.mReadBack;
        return true;
    }

    bool NullRenderer::takeGuiCopy(const GuiSlot texture, const std::span<std::uint8_t> into)
    {
        const GuiTexture& copied = textureAt(texture);
        if (!copied.mCopied)
            return false;

        const std::size_t bytes = std::size_t{ copied.mWidth } * copied.mHeight * 4;
        std::fill_n(into.begin(), std::min(bytes, into.size()), std::uint8_t{ 0 });
        return true;
    }

    GuiSlot NullRenderer::addGuiTexture(const std::uint32_t width, const std::uint32_t height)
    {
        // As a device refuses a size no image takes: a widget made at nought fails that one texture.
        if (width == 0 || height == 0)
            return GuiSlot();
        return GuiSlot(mGuiTextures.take(GuiTexture{ .mWidth = width, .mHeight = height, .mCopied = false }).at());
    }

    std::span<std::uint8_t> NullRenderer::lendGuiTexture(const GuiSlot texture, const GuiRegion& region)
    {
        [[maybe_unused]] const GuiTexture& lent = textureAt(texture);
        assert(!mLent.has_value() && "a second rectangle lent before the first was sent");
        assert(region.mX + region.mWidth <= lent.mWidth && region.mY + region.mHeight <= lent.mHeight
            && "a rectangle outside its texture");
        mLent = texture;

        const std::size_t bytes = std::size_t{ region.mWidth } * region.mHeight * 4;
        if (mLending.size() < bytes)
            mLending.resize(bytes);
        return std::span<std::uint8_t>(mLending.data(), bytes);
    }

    void NullRenderer::sendGuiTexture([[maybe_unused]] const GuiSlot texture)
    {
        assert(mLent == texture && "a texture sent that was not lent");
        mLent.reset();
    }

    void NullRenderer::dropGuiTexture(const GuiSlot texture)
    {
        assert(!texture.isNone() && "a gui texture nothing names");
        mGuiTextures.free(GuiTextureRow(texture.at()));
    }

    void NullRenderer::resize(const std::uint32_t width, const std::uint32_t height)
    {
        mExtents = extentsFor(width, height, mProfile.mUpscale);
    }

    void NullRenderer::setUpscale(const Upscale upscale)
    {
        mProfile.mUpscale = upscale;
        mExtents = extentsFor(mExtents.mOutputWidth, mExtents.mOutputHeight, upscale);
    }

    void NullRenderer::setGamma(const float gamma)
    {
        assert(gamma > 0.0f && "a gamma its reader should have refused");
        assert(std::isfinite(gamma) && "a gamma its reader should have refused");
        mProfile.mGamma = gamma;
    }

    void NullRenderer::setIndirectLighting(const bool traced)
    {
        mProfile.mReconstruction.mSampling.mIndirect = traced;
    }

    void NullRenderer::setBounceRays(const std::uint32_t rays)
    {
        assert(rays >= 1 && "a count its reader should have refused");
        assert(rays <= Shaders::MAX_BOUNCE_RAYS && "a count its reader should have refused");
        mProfile.mReconstruction.mSampling.mBounceRays = rays;
    }

    FrameTraced NullRenderer::renderFrame(const FrameRequest& request)
    {
        assert(mWorld.mIdentity != SceneIdentity{} && "a frame traced before the world's scene was set");
        // The host collects a frame before it places the next where the ring is full
        // (`collectFrame`), so a frame never finds the ring full here.
        assert(mUnreportedCount < sFramesInFlight && "a frame traced into a full ring");
        ++mUnreportedCount;
        mUnreported[mUnreportedCount - 1] = Unreported{ .mFrame = mFrames++,
            .mInFlight = mUnreportedCount,
            .mReconstruction
            = mProfile.reconstructionFor(UpscalerInput::Filtered, request.mOptions.mReconstruction, mExtents) };
        mOpen = false;
        WorldOptions described;
        return mDescriber.describe(request, mWorld.mOrigin, described);
    }

    void NullRenderer::skipFrame()
    {
        if (!mOpen)
            return;
        ++mFrames;
        mOpen = false;
    }

    FrameResult NullRenderer::resultOf(const Unreported& frame) const
    {
        FrameResult result;
        result.mFrame = frame.mFrame;
        result.mInFlight = frame.mInFlight;
        result.mReconstruction = frame.mReconstruction;
        return result;
    }

    std::optional<FrameResult> NullRenderer::finishFrame()
    {
        if (mUnreportedCount == 0)
            return std::nullopt;

        const FrameResult result = resultOf(mUnreported[0]);
        std::shift_left(mUnreported.begin(), mUnreported.end(), 1);
        --mUnreportedCount;
        return result;
    }

    std::optional<FrameResult> NullRenderer::collectFrame()
    {
        if (mUnreportedCount < sFramesInFlight)
            return std::nullopt;
        return finishFrame();
    }

    MemoryPrices NullRenderer::priceMemory() const
    {
        // No device charges anything over the texels: each texture at its texels' bytes, up to a side of 4096, and
        // no structure priced, as none is built.
        MemoryPrices prices;
        for (const TextureFormat format : sPricedFormats)
            for (std::uint32_t side = 1; side <= 4096; side *= 2)
            {
                const std::uint64_t bytes = chainTexelBytes(format, side);
                prices.mTextures.push_back(TexturePrice{ .mFormat = format,
                    .mSide = side,
                    .mLevels = chainLevels(side),
                    .mTexelBytes = bytes,
                    .mBytes = bytes,
                    .mAlignment = 1,
                    .mKinds = 0 });
            }
        return prices;
    }

    std::string NullRenderer::describeDevice() const
    {
        return "no device: the null renderer, which keeps every promise and draws nothing";
    }

    void NullRenderer::readPixels(std::vector<std::uint8_t>& pixels)
    {
        pixels.assign(std::size_t{ mExtents.mOutputWidth } * mExtents.mOutputHeight * 4, 0);
    }

    void NullRenderer::readDeepPixels(std::vector<std::uint16_t>& samples)
    {
        samples.assign(std::size_t{ mExtents.mOutputWidth } * mExtents.mOutputHeight * 4, 0);
    }
}
