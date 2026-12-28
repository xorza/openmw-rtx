#include "runsetup.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <optional>
#include <string>

#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>

#include "rtxbackend.hpp"
#include "rtxsettings.hpp"

namespace MWRender
{
    namespace
    {
        /// Whether an environment variable is set to anything other than nothing or `0`.
        bool askedFor(const char* name)
        {
            const char* const value = std::getenv(name);
            return value != nullptr && *value != '\0' && std::strcmp(value, "0") != 0;
        }
    }

    std::string describe(const RunSetup& setup)
    {
        const Rtx::RunProfile& run = setup.mRun;
        const Rtx::ValidationOptions& validation = run.mValidation;
        const Rtx::SamplingSwitches& sampling = run.mProfile.mReconstruction.mSampling;
        const MirrorKnobs& mirror = setup.mMirror;
        return std::format(
            "backend {}, window {}, validation {}{}, breadcrumbs {}, upscale {} by {}, {}, {}, "
            "distant statics {}, groundcover {}, {}, {}, {}, environment maps {}, "
            "kernels {}, content store {}, video memory {}, resource caches {}, a build that {}validates by default",
            sRtxBackendNames.name(setup.mBackend), setup.mHeadless ? "hidden" : "shown",
            Rtx::sValidationNames.name(validation.mLevel), validation.mWatchSubmits ? " with every submit watched" : "",
            validation.mBreadcrumbs ? "on" : "off", Rtx::sUpscaleNames.name(run.mProfile.mUpscale),
            Rtx::sUpscalerNames.name(run.mProfile.mUpscaler),
            describeIndirectLight(sampling.mIndirect, sampling.mBounceRays), describeReach(mirror.mReach),
            mirror.mDistantStatics ? std::format("on, min size {}", mirror.mMinSize) : std::string("off"),
            mirror.mGroundcoverReach > 0.0f
                ? std::format("to {} units at density {}, {}", mirror.mGroundcoverReach, mirror.mGroundcoverDensity,
                      mirror.mGroundcoverLampLit ? "lamp-lit" : "not lamp-lit")
                : std::string("off"),
            describeAnisotropy(run.mProfile.mAnisotropy), describeGamma(run.mProfile.mGamma),
            describeHdr(run.mProfile.mHdr), run.mProfile.mLitEnvironmentMaps ? "lit" : "unlit",
            setup.mKernels == Rtx::KernelSet::Drawing ? "drawing" : "every",
            setup.mContentStore.has_value() ? "on" : "off",
            run.mMemoryBudget.has_value() ? std::format("held to {} bytes", *run.mMemoryBudget)
                                          : std::string("as the device states it"),
            setup.mCacheBudget.has_value() ? std::format("held to {} bytes", *setup.mCacheBudget)
                                           : std::string("as the system's memory leaves them"),
            Rtx::sValidationByDefault ? "" : "never ");
    }

    std::string describeIndirectLight(const bool indirect, const std::uint32_t bounceRays)
    {
        if (!indirect)
            return "indirect light off";
        return std::format("indirect light by {} bounce ray{}", bounceRays, bounceRays == 1 ? "" : "s");
    }

    std::string describeReach(const Rtx::LandReach& reach)
    {
        if (reach.mCells > 0.0f)
            return std::format("the world built {} cells out", reach.mCells);
        return std::format("the world built to the viewing distance, {} units", reach.mViewingDistance);
    }

    std::string describeAnisotropy(const std::uint32_t anisotropy)
    {
        return std::format("anisotropy {}", anisotropy);
    }

    std::string describeGamma(const float gamma)
    {
        return std::format("gamma {}", gamma);
    }

    std::string describeHdr(const bool hdr)
    {
        return hdr ? "HDR where the display takes it" : "HDR off";
    }

    Rtx::ValidationOptions askedValidation(Rtx::ValidationOptions validation)
    {
        if (askedFor("OPENMW_RTX_SYNC_VALIDATION"))
            validation.mLevel = std::max(validation.mLevel, Rtx::ValidationLevel::Sync);
        if (askedFor("OPENMW_RTX_GPU_VALIDATION"))
            validation.mLevel = Rtx::ValidationLevel::Gpu;
        validation.mWatchSubmits = validation.mWatchSubmits || askedFor("OPENMW_RTX_WATCH_SUBMITS");
        validation.mBreadcrumbs = validation.mBreadcrumbs || askedFor("OPENMW_RTX_BREADCRUMBS");
        return validation;
    }

    RtxBackend askedBackend()
    {
        const char* const named = std::getenv("OPENMW_RTX_BACKEND");
        if (named == nullptr || *named == '\0')
            return RtxBackend::Vulkan;
        return sRtxBackendNames.require(named, "a backend `OPENMW_RTX_BACKEND` names");
    }

    RunSetup playedRunSetup(const std::filesystem::path& cachePath)
    {
        const RtxSettings settings = RtxSettings::derive(RtxSettingValues::fromRegistry());
        const RtxBackend backend = askedBackend();

        Rtx::RenderProfile profile{
            .mExposure = Rtx::ExposureRule{},
            .mRadianceWidth = Rtx::RadianceWidth::Shown,
        };
        settings.applyTo(profile);

        return RunSetup{
            .mRun = {
                .mProfile = profile,
                .mValidation
                = { .mLevel = Rtx::sValidationByDefault ? Rtx::ValidationLevel::On : Rtx::ValidationLevel::Off },
            },
            .mMirror = settings.mMirror,
            .mBackend = backend,
            .mHeadless = backend == RtxBackend::Null,
            .mSettled = std::nullopt,
            .mContentStore
            = cachePath.empty() ? std::nullopt : std::optional(cachePath / Rtx::sContentStoreFolder),
        };
    }
}
