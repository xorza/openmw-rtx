#pragma once

#include <components/rtx/frame/upscaledframe.hpp>
#include <components/rtxvulkan/denoise/compositepass.hpp>
#include <components/rtxvulkan/denoise/denoisepasses.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>

#include "spritepasses.hpp"
#include "traceinputs.hpp"
#include "tracekernels.hpp"

namespace Threads {
class ThreadSystem;
}

namespace RtxVulkan {
class Device;

/// What every chain shares, whichever camera it is for: the layouts every `GBuffer` and every `FogVolume` is shaped
/// by, and the passes every trace runs. The renderer keeps one, built once, since a pipeline is a compile. Owned
/// here, so a chain that holds this is correct whatever order its holder declares its members in.
struct TracePasses {
    /// @param textureLayout what every scene's texture array is shaped by, which the trace reads.
    /// @param counting `RendererOptions::mReporting`: whether the trace counts what its rays met.
    /// @param specialize `RenderProfile::mSpecializeKernels`.
    /// @param masks whether the trace writes the masks the upscaler reads, which the kernels are
    ///        specialized on (`Upscaler::getMasks`).
    TracePasses(
        Threads::ThreadSystem& threads,
        const Device& device,
        const SetLayout& textureLayout,
        bool counting,
        bool specialize,
        Rtx::UpscaleMasks masks
    );

    /// Pinned: the trace's inputs keep the channel and volume layouts beside them by reference, and the
    /// kernels the inputs' layouts.
    TracePasses(const TracePasses&) = delete;
    TracePasses& operator=(const TracePasses&) = delete;
    ~TracePasses() = default;

    /// Whether the trace writes the masks the upscaler reads, which every chain keeps whole or a
    /// texel wide by (`ChannelKeeping::mMasks`).
    const Rtx::UpscaleMasks mMasks;

    SetLayout mChannels;
    SetLayout mFog;

    /// Set 0 of every kernel of the trace, and the layouts they are made against.
    TraceInputs mInputs;

    /// Every kernel the trace can ever need is compiled here, on threads of its own — ten
    /// seconds on a cold cache, measured — and waited for ahead of every trace, because a frame
    /// that stopped for one was a device reset.
    TraceKernels mKernels;
    CompositePass mComposite;

    /// One bin for everything binned: what differs per scene is the tables, and the camera
    /// arrives with the frame. And one shade, which runs ahead of the bin over the same tables.
    SpriteBinPass mSpriteBin;
    SpriteShadePass mSpriteShade;

    DenoisePasses mDenoise;
};
} // namespace RtxVulkan
