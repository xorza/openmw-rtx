#include <array>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <osg/Vec2i>

#include <apps/openmw/mwrender/rtx/run/mirrorknobs.hpp>
#include <apps/openmw/mwrender/rtx/run/runsetup.hpp>
#include <apps/rtxtool/model/frameuse.hpp>
#include <apps/rtxtool/model/premises.hpp>
#include <apps/rtxtool/model/runidentity.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>

namespace RtxTool
{
    namespace
    {
        /// **The header names who carried the run's picture**: the console, a remote session, whose figures are not
        /// ones to quote, or that the system did not say, on the report's first line and in the record.
        TEST(RtxPremisesTest, theHeaderNamesTheSession)
        {
            using Platform::Process::DesktopSession;
            struct Case
            {
                std::optional<DesktopSession> mSession;
                std::string_view mReport;
                std::string_view mJson;
            };
            constexpr std::array cases{
                Case{ std::nullopt, "\nrun  a release build, layers off, session not said, not measured, ",
                    R"("session": null, )" },
                Case{ DesktopSession::Console, "\nrun  a release build, layers off, session console, not measured, ",
                    R"("session": "console", )" },
                Case{ DesktopSession::Remote,
                    "\nrun  a release build, layers off, session remote, not one to quote, not measured, ",
                    R"("session": "remote", )" },
            };
            for (const Case& expected : cases)
            {
                SCOPED_TRACE(expected.mJson);
                BenchHeader header;
                header.mSession = expected.mSession;
                EXPECT_TRUE(describeHeader(header).starts_with(expected.mReport)) << describeHeader(header);
                EXPECT_NE(recordHeaderLine(header).find(expected.mJson), std::string::npos) << recordHeaderLine(header);
            }
        }

        /// A header whose every premise differs from its default, but for the few the renderer never lets.
        BenchHeader everyPremise()
        {
            BenchHeader header{ .mSuite = "near",
                .mAsserts = true,
                .mUse = FrameUse::Timed,
                .mKeepsFrames = true,
                .mTurnsWeather = true,
                .mPlayed = true,
                .mStep = 0.0625f,
                .mExtents = { .mRenderWidth = 960, .mRenderHeight = 540, .mOutputWidth = 1920, .mOutputHeight = 1080 },
                .mReconstruction = Rtx::Reconstruction{ .mFilter = Rtx::LightFilter::Renderer,
                    .mUpscale = Rtx::Upscale::Performance,
                    .mJitter = true,
                    .mJitterPhases = 32,
                    .mLevelBias = -1.0f,
                    .mNoise = Rtx::NoiseSource::WhiteHash,
                    .mSampling = { .mShadowFloor = 0.0625f,
                        .mLampCandidates = 4,
                        .mIndirect = false,
                        .mBounceRays = 3,
                        .mRelief = false,
                        .mWaterInterleave = false },
                    .mFilters = { .mAntilag = false,
                        .mHistoryFix = false,
                        .mDualMotion = false,
                        .mAntiFirefly = false,
                        .mLampMotion = false,
                        .mHistorySeconds = 0.5f,
                        .mLayerHistorySeconds = 0.125f },
                    .mSoftEdgeDither = true },
                .mMeasured = 1200,
                .mWarmup = 120,
                .mValidating = true,
                .mHugePageShare = 0.25f,
                .mSession = Platform::Process::DesktopSession::Remote,
                .mIdentity = RunIdentity{ .mBuild = "OpenMW-RTX 1.0",
                    .mDevice = "a card, a driver 1.2",
                    .mShaders = "spirv",
                    .mShadersDigest = 0xab,
                    .mCensus = true,
                    .mContent = { "Morrowind.esm", "a \"mod\".esp" } } };
            Rtx::RunProfile& run = header.mSetup.mRun;
            run.mProfile.mUpscaler = Rtx::UpscalerChoice::Dlss;
            run.mProfile.mAnisotropy = 16;
            run.mProfile.mGamma = 2.2f;
            run.mProfile.mHdr = true;
            run.mProfile.mDither = false;
            run.mProfile.mLitEnvironmentMaps = true;
            run.mProfile.mShow = Rtx::SurfaceView::Albedo;
            run.mProfile.mExposure = Rtx::FixedExposure{ 1.5f };
            run.mProfile.mStressOverlapMs = 8.0;
            run.mProfile.mSpecializeKernels = false;
            run.mProfile.mRadianceWidth = Rtx::RadianceWidth::Shown;
            run.mValidation = Rtx::ValidationOptions{
                .mShaders = Rtx::ShaderValidation::Skipped, .mWatchSubmits = true, .mBreadcrumbs = true
            };
            run.mMemoryBudget = 512ull * 1024 * 1024;
            run.mReservedUpscales = { Rtx::Upscale::Quality, Rtx::Upscale::Native };
            run.mPipelineCode = "code";
            run.mZoneCounters = true;
            header.mSetup.mMirror = MWRender::MirrorKnobs{ .mReach = { .mCells = 4.0f, .mViewingDistance = 7168.0f },
                .mDistantStatics = false,
                .mMinSize = 0.0125f,
                .mGroundcoverReach = 6144.0f,
                .mGroundcoverDensity = 0.5f,
                .mGroundcoverLampLit = false,
                .mDigests = true };
            header.mSetup.mHeadless = true;
            header.mSetup.mWindowPixels = osg::Vec2i(1920, 1080);
            header.mSetup.mInterface = false;
            header.mSetup.mSettled = false;
            header.mSetup.mStandsAtChange = Rtx::HoldTier::Shown;
            header.mSetup.mCacheBudget = 256ull * 1024 * 1024;
            header.mSetup.mSteppedExpiry = MWRender::SteppedExpiry::AsTheGame;
            header.mSetup.mContentStore = "store";
            header.mSetup.mKernels = Rtx::KernelSet::Every;
            return header;
        }

        /// **The record's header holds every premise once, and names under `shared` those no switch is about**: the
        /// build, the card, the layers, the session, the content and the pages, which an A/B's sides may not differ in.
        TEST(RtxPremisesTest, theRecordHoldsEveryPremiseAndNamesTheRunsOwn)
        {
            constexpr std::string_view expected
                = R"({"header": {"record": 3, "shared": ["asserts", "validation", "session", "use", "build", "device", )"
                  R"("census", "content", "radiance", "validatesShaders", "watchSubmits", "breadcrumbs", )"
                  R"("backend", "standsAtChange", "steppedExpiry", "everyKernel", "maps", "hugePageShare"], )"
                  R"("asserts": true, "validation": true, "session": "remote", "use": "timed", "keepsFrames": true, )"
                  R"("turnsWeather": true, "suite": "near", "build": "OpenMW-RTX 1.0", )"
                  R"("device": "a card, a driver 1.2", "shaders": "spirv", "shadersDigest": "00000000000000ab", )"
                  R"("census": true, "content": ["Morrowind.esm", "a \"mod\".esp"], "output": [1920, 1080], )"
                  R"("render": [960, 540], "upscale": "performance", "lightFilter": "renderer", "jittered": true, )"
                  R"("jitterPhases": 32, "noise": "white-hash", "levelBias": -1.000, "antilag": false, )"
                  R"("historySeconds": 0.500, "layerHistorySeconds": 0.125, "historyFix": false, )"
                  R"("dualMotion": false, "antiFirefly": false, "lampMotion": false, "shadowFloor": 0.0625, )"
                  R"("lampCandidates": 4, "indirect": false, "bounceRays": 3, "relief": false, )"
                  R"("softEdgeDither": true, "waterInterleave": false, "upscaler": "dlss", "anisotropy": 16, )"
                  R"("gamma": 2.200, "hdr": true, "dither": false, "litEnvironmentMaps": true, "show": "albedo", )"
                  R"("exposure": 1.5000, "variants": false, "holdMs": 8.000, "radiance": "shown", "landCells": 4.0, )"
                  R"("viewingDistance": 7168.0, "distantStatics": false, "minSize": 0.0125, "grassReach": 6144.0, )"
                  R"("grassDensity": 0.500, "grassLampLit": false, "digests": true, "validatesShaders": false, )"
                  R"("watchSubmits": true, "breadcrumbs": true, "backend": "vulkan", )"
                  R"("window": false, "windowPixels": [1920, 1080], "interface": false, "settled": false, )"
                  R"("standsAtChange": "shown", "memoryBudget": 536870912, "cacheBudget": 268435456, )"
                  R"("steppedExpiry": true, "contentStore": "store", "everyKernel": true, )"
                  R"("reservedUpscales": ["quality", "native"], "pipelineCode": true, "zoneCounters": true, )"
                  R"("frames": 1200, "warmup": 120, "step": 0.0625, "maps": "player", "hugePageShare": 0.2500}})"
                  "\n";
            EXPECT_EQ(recordHeaderLine(everyPremise()), expected);

            // **Each once**, or a reader of the JSON takes the last of two.
            std::set<std::string_view> keys;
            for (const Premise& premise : premisesOf(BenchHeader{}))
                EXPECT_TRUE(keys.insert(premise.mKey).second) << premise.mKey;
        }

        /// **The report says the same premises in the same order**, on lines broken at a comma and no longer than a
        /// report's, and leaves to the record what no reader of a table asks.
        TEST(RtxPremisesTest, theReportSaysThePremisesInTheRecordsOrder)
        {
            const std::string report = describeHeader(everyPremise());
            ASSERT_TRUE(report.starts_with("\nrun  "));
            ASSERT_TRUE(report.ends_with('\n'));
            std::string unwrapped;
            for (std::size_t at = 6; at < report.size();)
            {
                const std::size_t end = report.find('\n', at);
                const std::string_view line = std::string_view(report).substr(at, end - at);
                EXPECT_LE(line.size(), 111u) << line;
                EXPECT_EQ(line.ends_with(','), end + 1 < report.size()) << line;
                unwrapped += line;
                if (line.ends_with(','))
                    unwrapped += ' ';
                at = end + 1 + 5;
            }
            EXPECT_EQ(unwrapped,
                "a build with asserts, not one to quote, layers on, not a figure to quote, session remote, not one to "
                "quote, measured, every frame kept, the weather turned, suite near, OpenMW-RTX 1.0, a card, a driver "
                "1.2, shader set spirv 00000000000000ab, 2 content files, 1920x1080 from 960x540, upscale performance, "
                "filter renderer, jitter on, noise white-hash, level bias -1.000, antilag off, history 0.5 s, layer "
                "history 0.125 s, history fix off, dual motion off, anti-firefly off, lamp motion off, shadow floor "
                "0.0625, lamp candidates 4, indirect off, bounce rays 3, relief off, soft edge dither on, water "
                "interleave off, upscaler dlss, anisotropy 16, gamma 2.20, HDR on, show albedo, exposure fixed at "
                "1.500, "
                "variants off, hold 8.0 ms, land 4.0 cells, viewing distance 7168, distant statics off, grass to 6144 "
                "at density 0.5, every submit watched, walks streamed, memory budget 512.0 MiB, cache budget 256.0 "
                "MiB, content store on, the pipelines' code written, counters read, step 0.0625 s, maps player, host "
                "pages 25% huge");

            // What nobody asked for is said as none, and what a run never had is not said.
            const std::string plain = describeHeader(BenchHeader{});
            for (const std::string_view said :
                { "grass off", "hold none", "exposure adapted", "walks as the step says", "memory budget none",
                    "content store off", "step the wall", "maps shipped", "host pages not said" })
                EXPECT_NE(plain.find(said), std::string::npos) << said << " in " << plain;
            for (const std::string_view unsaid : { "suite", "content file", "shaders", ", ," })
                EXPECT_EQ(plain.find(unsaid), std::string::npos) << unsaid << " in " << plain;
        }
    }
}
