#include "tracepasses.hpp"

#include <cassert>

#include <components/rtxvulkan/frame/gbuffer.hpp>

#include "fogvolume.hpp"

namespace RtxVulkan {
TracePasses::TracePasses(
    Threads::ThreadSystem& threads,
    const Device& device,
    const SetLayout& textureLayout,
    const bool counting,
    const bool specialize,
    const Rtx::UpscaleMasks masks
)
    : mMasks(masks)
    , mChannels(GBuffer::describeLayout(device))
    , mFog(FogVolume::describeLayout(device))
    , mInputs(device, textureLayout, mChannels, mFog)
    , mKernels(
          threads,
          device,
          mInputs.layouts(),
          KernelOptions{ .mCounting = counting, .mSpecialize = specialize, .mMasks = masks }
      )
    , mComposite(device, masks)
    , mSpriteBin(device)
    , mSpriteShade(device)
    , mDenoise(device, masks) {}
} // namespace RtxVulkan
