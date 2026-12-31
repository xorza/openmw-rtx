#include "rtxsettings.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <format>
#include <utility>

#include <components/crashcatcher/notes/inputerror.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/settings/values.hpp>

namespace MWRender {
static_assert(
    Settings::RTXCategory::sMaxDistantLandCells == Rtx::LandReach::sMostCells,
    "the setting's bound and the reach's are one number"
);
static_assert(
    Settings::RTXCategory::sMaxBounceRays == Rtx::Shaders::MAX_BOUNCE_RAYS,
    "the setting's bound and the shaders' are one number"
);

RtxSettingValues RtxSettingValues::fromRegistry() {
    return RtxSettingValues{
        .mUpscale = Settings::rtx().mUpscale.get(),
        .mUpscaler = Settings::rtx().mUpscaler.get(),
        .mIndirectLighting = Settings::rtx().mIndirectLighting,
        .mBounceRays = Settings::rtx().mBounceRays,
        .mDistantLandCells = Settings::rtx().mDistantLandCells,
        .mViewingDistance = Settings::camera().mViewingDistance,
        .mObjectPaging = Settings::terrain().mObjectPaging,
        .mObjectPagingMinSize = Settings::terrain().mObjectPagingMinSize,
        .mGroundcover = Settings::groundcover().mEnabled,
        .mGroundcoverDistance = Settings::groundcover().mRenderingDistance,
        .mGroundcoverDensity = Settings::groundcover().mDensity,
        .mGroundcoverPointLighting = Settings::groundcover().mPointLighting,
        .mAnisotropy = Settings::general().mAnisotropy,
        .mGamma = Settings::video().mGamma,
        .mHdr = Settings::rtx().mHdr,
        .mLitEnvironmentMaps = Settings::shaders().mApplyLightingToEnvironmentMaps,
    };
}

RtxSettings RtxSettings::derive(const RtxSettingValues& values) {
    // The registry holds the setting to a finite number over nought; a harness's line holds
    // nothing, and past either end the picture is all black, all white or no number at all.
    if (!(values.mGamma > 0.0f && std::isfinite(values.mGamma))) {
        throw Crash::InputError(std::format("a gamma of {} is not a finite number greater than nought", values.mGamma));
    }

    if (values.mBounceRays < 1 || std::cmp_greater(values.mBounceRays, Rtx::Shaders::MAX_BOUNCE_RAYS)) {
        throw Crash::InputError(
            std::format("{} bounce rays is outside one to {}", values.mBounceRays, Rtx::Shaders::MAX_BOUNCE_RAYS)
        );
    }
    assert(values.mUpscale != Upscaling::Upscale::Off && "no upscaler named as a mode");

    return RtxSettings{
            .mUpscale = values.mUpscale,
            .mUpscaler = values.mUpscaler,
            .mIndirectLighting = values.mIndirectLighting,
            .mBounceRays = static_cast<std::uint32_t>(values.mBounceRays),
            .mMirror = {
                .mReach = { .mCells = values.mDistantLandCells, .mViewingDistance = values.mViewingDistance },
                .mDistantStatics = values.mObjectPaging,
                .mMinSize = values.mObjectPagingMinSize,
                .mGroundcoverReach = values.mGroundcover ? values.mGroundcoverDistance : 0.0f,
                .mGroundcoverDensity = values.mGroundcoverDensity,
                .mGroundcoverLampLit = values.mGroundcoverPointLighting,
            },
            .mAnisotropy = static_cast<std::uint32_t>(std::max(values.mAnisotropy, 1)),
            .mGamma = values.mGamma,
            .mHdr = values.mHdr,
            .mLitEnvironmentMaps = values.mLitEnvironmentMaps,
        };
}

void RtxSettings::applyTo(Rtx::RenderProfile& profile) const {
    profile.mUpscale = mUpscaler == Upscaling::UpscalerChoice::Off ? Upscaling::Upscale::Off : mUpscale;
    profile.mUpscaler = mUpscaler;
    profile.mReconstruction.mSampling.mIndirect = mIndirectLighting;
    profile.mReconstruction.mSampling.mBounceRays = mBounceRays;
    profile.mAnisotropy = mAnisotropy;
    profile.mGamma = mGamma;
    profile.mHdr = mHdr;
    profile.mLitEnvironmentMaps = mLitEnvironmentMaps;
}
} // namespace MWRender
