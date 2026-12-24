#include "premises.hpp"

#include <array>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include <apps/openmw/mwrender/rtx/mirrorknobs.hpp>
#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/rtxtool/instruments/jsontext.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/namedenum.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/upscale.hpp>

#include "heapdescription.hpp"

namespace RtxTool
{
    namespace
    {
        /// The scale a fixed exposure states, or nothing for one measured or held.
        std::optional<float> fixedScaleOf(const Rtx::ExposureRule& exposure)
        {
            const Rtx::FixedExposure* fixed = std::get_if<Rtx::FixedExposure>(&exposure);
            return fixed != nullptr ? std::optional<float>(fixed->mScale) : std::nullopt;
        }

        /// What the renderer was made with, as the report's header has it, one key a premise.
        std::string asJson(const MWRender::RunSetup& setup, const std::optional<float>& step)
        {
            const Rtx::RenderProfile& profile = setup.mRun.mProfile;
            const MWRender::MirrorKnobs& mirror = setup.mMirror;
            return std::format(R"("filter": {}, "jitter": {}, "gamma": {}, "show": "{}", )"
                               R"("exposure": {}, "exposureHeld": {}, "variants": {}, "holdMs": {}, )"
                               R"("landCells": {}, "viewingDistance": {}, "distantStatics": {}, "step": {}, )"
                               R"("settled": {}, "memoryBudget": {}, "cacheBudget": {})",
                profile.mReconstruction.mDenoise, profile.mReconstruction.mJitter, jsonNumber(profile.mGamma, 3),
                Rtx::sSurfaceViewNames.name(profile.mShow), jsonOptional(fixedScaleOf(profile.mExposure)),
                std::holds_alternative<Rtx::HeldExposure>(profile.mExposure), profile.mSpecializeKernels,
                jsonNumber(profile.mStressOverlapMs, 3), jsonNumber(mirror.mReach.mCells, 1),
                jsonNumber(mirror.mReach.mViewingDistance, 1), mirror.mDistantStatics, jsonOptional(step),
                jsonOptional(setup.mSettled), jsonOptional(setup.mRun.mMemoryBudget), jsonOptional(setup.mCacheBudget));
        }

        std::string describeExposure(const Rtx::ExposureRule& exposure)
        {
            if (const Rtx::FixedExposure* fixed = std::get_if<Rtx::FixedExposure>(&exposure))
                return std::format("fixed at {:.3f}", fixed->mScale);
            return std::holds_alternative<Rtx::HeldExposure>(exposure) ? "held" : "adapted";
        }

        std::string describeStep(const std::optional<float>& step)
        {
            return step.has_value() ? std::format("{:.4f} s", *step) : std::string("the wall");
        }

        /// Whose patterns named the companion maps: the player's in a played session, the shipped
        /// file's in every other.
        std::string_view describeMaps(const bool played)
        {
            return played ? "player" : "shipped";
        }

        std::string_view describeSettled(const std::optional<bool>& settled)
        {
            if (!settled.has_value())
                return "as the step says";
            return *settled ? "settled" : "streamed";
        }

        std::string describeHugePages(const std::optional<float>& share)
        {
            return share.has_value() ? std::format("{:.0f}% huge", *share * 100.0f) : std::string("not said");
        }

        constexpr Rtx::NamedEnum sSessionNames{ std::array{
            std::pair{ Platform::Process::DesktopSession::Console, std::string_view("console") },
            std::pair{ Platform::Process::DesktopSession::Remote, std::string_view("remote") },
        } };

        std::string describeSession(const std::optional<Platform::Process::DesktopSession>& session)
        {
            if (!session.has_value())
                return "not said";
            return std::format("{}{}", sSessionNames.name(*session),
                *session == Platform::Process::DesktopSession::Remote ? ", not one to quote" : "");
        }

        std::string sessionAsJson(const std::optional<Platform::Process::DesktopSession>& session)
        {
            return session.has_value() ? std::format(R"("{}")", sSessionNames.name(*session)) : std::string("null");
        }
    }

    std::string describeHeader(const BenchHeader& header)
    {
        // The build, the layers and the session first, because each makes every figure below one not to quote, and
        // the command's own word on whether it measures beside them.
        const Rtx::RenderProfile& profile = header.mSetup.mRun.mProfile;
        const MWRender::MirrorKnobs& mirror = header.mSetup.mMirror;
        std::string out = std::format("\nrun  {}, layers {}, session {}, {}{}{}\n",
            header.mAsserts ? "a build with asserts, not one to quote" : "a release build",
            header.mValidating ? "on, not a figure to quote" : "off", describeSession(header.mSession),
            header.mMeasures ? "measured" : "not measured", header.mHashed ? ", every frame hashed" : "",
            header.mTurnsWeather ? ", the weather turned" : "");
        const Rtx::Reconstruction& resolved = header.mReconstruction;
        out += std::format(
            "     {}x{} from {}x{}, upscale {}, filter {}, jitter {}, noise {}, level bias {:.3f}, "
            "antilag {}, history {:g} s, layer history {:g} s, history fix {}, dual motion {}, anti-firefly {}, lamp "
            "motion {}, shadow floor {:.4f}, lamp candidates {}, indirect {}, bounce rays {}, relief {}, soft edge "
            "dither {}, water interleave {}\n",
            header.mExtents.mOutputWidth, header.mExtents.mOutputHeight, header.mExtents.mRenderWidth,
            header.mExtents.mRenderHeight, Rtx::sUpscaleNames.name(resolved.mUpscale),
            Rtx::sLightFilterNames.name(resolved.mFilter), resolved.mJitter ? "on" : "off",
            Rtx::sNoiseSourceNames.name(resolved.mNoise), resolved.mLevelBias,
            resolved.mFilters.mAntilag ? "on" : "off", resolved.mFilters.mHistorySeconds,
            resolved.mFilters.mLayerHistorySeconds, resolved.mFilters.mHistoryFix ? "on" : "off",
            resolved.mFilters.mDualMotion ? "on" : "off", resolved.mFilters.mAntiFirefly ? "on" : "off",
            resolved.mFilters.mLampMotion ? "on" : "off", resolved.mSampling.mShadowFloor,
            resolved.mSampling.mLampCandidates, resolved.mSampling.mIndirect ? "on" : "off",
            resolved.mSampling.mBounceRays, resolved.mSampling.mRelief ? "on" : "off",
            resolved.mSoftEdgeDither ? "on" : "off", resolved.mSampling.mWaterInterleave ? "on" : "off");
        out += std::format("     gamma {:.2f}, show {}, exposure {}, variants {}, hold {}\n", profile.mGamma,
            Rtx::sSurfaceViewNames.name(profile.mShow), describeExposure(profile.mExposure),
            profile.mSpecializeKernels ? "on" : "off",
            profile.mStressOverlapMs > 0.0 ? std::format("{:.1f} ms", profile.mStressOverlapMs) : std::string("none"));
        out += std::format(
            "     land {:.1f} cells, viewing distance {:.0f}, distant statics {}, maps {}, step {}, walks {}, "
            "memory budget {}, cache budget {}, host pages {}\n",
            mirror.mReach.mCells, mirror.mReach.mViewingDistance, mirror.mDistantStatics ? "on" : "off",
            describeMaps(header.mPlayed), describeStep(header.mStep), describeSettled(header.mSetup.mSettled),
            describeBudget(header.mSetup.mRun.mMemoryBudget), describeBudget(header.mSetup.mCacheBudget),
            describeHugePages(header.mHugePageShare));
        return out;
    }

    std::string recordHeaderLine(const BenchHeader& header)
    {
        std::ostringstream line;

        line << R"({"header": {)"
             << std::format(R"("record": {}, "suite": {}, )", sRecordVersion, jsonString(header.mSuite))
             << std::format(R"("output": [{}, {}], )", header.mExtents.mOutputWidth, header.mExtents.mOutputHeight)
             << std::format(R"("render": [{}, {}], )", header.mExtents.mRenderWidth, header.mExtents.mRenderHeight)
             << std::format(R"("upscale": "{}", "lightFilter": "{}", "jittered": {}, )",
                    Rtx::sUpscaleNames.name(header.mReconstruction.mUpscale),
                    Rtx::sLightFilterNames.name(header.mReconstruction.mFilter), header.mReconstruction.mJitter)
             << std::format(
                    R"("noise": "{}", "levelBias": {}, "antilag": {}, "historySeconds": {}, )"
                    R"("layerHistorySeconds": {}, )"
                    R"("historyFix": {}, "dualMotion": {}, "antiFirefly": {}, "lampMotion": {}, "shadowFloor": {}, )"
                    R"("lampCandidates": {}, )"
                    R"("indirect": {}, "bounceRays": {}, "relief": {}, "softEdgeDither": {}, "waterInterleave": {}, )",
                    Rtx::sNoiseSourceNames.name(header.mReconstruction.mNoise),
                    jsonNumber(header.mReconstruction.mLevelBias, 3), header.mReconstruction.mFilters.mAntilag,
                    jsonNumber(header.mReconstruction.mFilters.mHistorySeconds, 3),
                    jsonNumber(header.mReconstruction.mFilters.mLayerHistorySeconds, 3),
                    header.mReconstruction.mFilters.mHistoryFix, header.mReconstruction.mFilters.mDualMotion,
                    header.mReconstruction.mFilters.mAntiFirefly, header.mReconstruction.mFilters.mLampMotion,
                    jsonNumber(header.mReconstruction.mSampling.mShadowFloor, 4),
                    header.mReconstruction.mSampling.mLampCandidates, header.mReconstruction.mSampling.mIndirect,
                    header.mReconstruction.mSampling.mBounceRays, header.mReconstruction.mSampling.mRelief,
                    header.mReconstruction.mSoftEdgeDither, header.mReconstruction.mSampling.mWaterInterleave)
             << std::format(R"("frames": {}, "warmup": {}, "validation": {}, )", header.mMeasured, header.mWarmup,
                    header.mValidating)
             << std::format(R"("asserts": {}, "measures": {}, "hashed": {}, "turnsWeather": {}, "maps": "{}", )"
                            R"("hugePageShare": {}, "session": {}, )",
                    header.mAsserts, header.mMeasures, header.mHashed, header.mTurnsWeather,
                    describeMaps(header.mPlayed), jsonOptional(header.mHugePageShare), sessionAsJson(header.mSession))
             << asJson(header.mSetup, header.mStep) << "}}\n";
        return std::move(line).str();
    }
}
