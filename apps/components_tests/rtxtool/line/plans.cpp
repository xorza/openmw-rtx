#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include <Base64.h>
#include <boost/program_options/parsers.hpp>
#include <boost/program_options/variables_map.hpp>
#include <osg/Vec2i>

#include <apps/components_tests/rtx/support/refusal.hpp>
#include <apps/rtxtool/line/framed.hpp>
#include <apps/rtxtool/line/options.hpp>
#include <apps/rtxtool/line/plans.hpp>
#include <apps/rtxtool/line/toolline.hpp>
#include <apps/rtxtool/line/verbs.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/frameuse.hpp>
#include <apps/rtxtool/model/linerefused.hpp>
#include <apps/rtxtool/model/runidentity.hpp>
#include <apps/rtxtool/model/tour.hpp>
#include <apps/rtxtool/pictures/compare.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtxvulkan/createrenderer.hpp>
#include <components/settings/values.hpp>
#include <components/testing/util.hpp>

namespace RtxTool
{
    namespace
    {
        namespace bpo = boost::program_options;

        /// A command as `dispatch` hands one over, for `arguments` under `verb`: the line read against the harness's
        /// own description with no configuration file. The frame is the test's, as `frameFrom` would have framed it.
        class RtxPlanTest : public testing::Test
        {
        protected:
            RtxPlanTest()
                : mShipped([] {
                    const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "plan-shipped.bin";
                    std::ofstream(file, std::ios::binary) << Base64::Base64::Encode(
                        "[Video]\ngamma = 1.25\n[Cells]\npreload distance = 1000\npreload num threads = 1\n"
                        "preload cell cache min = 12\npreload cell cache max = 20\n[Physics]\nasync num threads = 1\n"
                        "[RTX]\nupscale = balanced\nupscaler = dlss\n");
                    return ShippedDefaults(file);
                }())
            {
            }

            /// Plans `arguments` under `verb` with `plan` over `framed`, keeping the line for as long as the command
            /// it is read into is asked.
            template <class Plan>
            auto planOf(const Verb verb, const std::vector<std::string>& arguments, Plan plan, Framed framed = Framed{})
            {
                bpo::variables_map variables;
                bpo::store(bpo::command_line_parser(arguments).options(mOptions.mDescription).run(), variables);
                bpo::notify(variables);
                mLine = mOptions.read(variables, verb);
                return plan(
                    Command{ mLine, mConfig, mOwnDirectory, Rtx::shippedVulkanShaders(), "shipped", verb, mShipped },
                    std::move(framed));
            }

            /// Plans a tour of two islands a sea apart, a room of the content's own and one `[interiors]` names.
            HostedRun planTourOf(const std::vector<std::string>& arguments, Framed framed = Framed{})
            {
                const auto map = [] {
                    WorldMap made;
                    made.mLand = { LandCell{ .mCell = osg::Vec2i(0, 0) }, LandCell{ .mCell = osg::Vec2i(10, 0) } };
                    made.mFiles = { "Morrowind.esm" };
                    made.mRooms = { Room{ .mName = "Arrille's Tradehouse", .mFile = 0, .mReferences = 50 },
                        Room{ .mName = "Balmora, Guild of Mages", .mFile = 0, .mReferences = 1 } };
                    made.mEyeIn = [](std::string_view) { return std::optional(Misc::WorldPosition()); };
                    return made;
                };
                return planOf(
                    Verb::Tour, arguments,
                    [&](const Command& command, Framed asked) { return planTourRun(command, std::move(asked), map); },
                    std::move(framed));
            }

            /// The names of the legs `run` flies.
            static std::vector<std::string> legsOf(const HostedRun& run)
            {
                std::vector<std::string> names;
                for (const Stop& stop : run.mRequest.mPlanWhereTheWorldStands(30.0f))
                    names.push_back(stop.mPlace.mName);
                return names;
            }

            const ToolOptions mOptions = makeOptions(Rtx::ValidationLevel::Off);
            Files::ConfigurationManager mConfig;
            const std::filesystem::path mOwnDirectory = TestingOpenMW::currentTestDirPath() / "own";
            const ShippedDefaults mShipped;
            ToolLine mLine;
        };

        /// **`check` holds the queue 8 ms behind the host unless its line names a hold**, which a test reaches as it
        /// reaches the verb's frame, and its frame is shown at the window's size in pixels. Every check a stop can
        /// answer is asked of it, and the first place writes every picture a stop can, into `--out`.
        TEST_F(RtxPlanTest, checkHoldsTheQueueAndAsksWhatEachPlaceCanAnswer)
        {
            const std::filesystem::path out = TestingOpenMW::currentTestDirPath() / "check";
            Framed framed;
            framed.mWindow.mWidth = sCheckFrame.mWidth;
            framed.mWindow.mHeight = sCheckFrame.mHeight;
            const HostedRun held = planOf(Verb::Check,
                { "--views=seyda-neen-ship", "--out=" + Files::pathToUnicodeString(out) }, planCheck, framed);
            const SessionRequest& request = held.mRequest;
            EXPECT_EQ(request.mSetup.mRun.mProfile.mStressOverlapMs, sCheckHoldMs);
            EXPECT_EQ(request.mSetup.mWindowPixels, osg::Vec2i(957, 539));
            EXPECT_EQ(held.mWindow.mWidth, 957u);
            EXPECT_EQ(held.mWindow.mHeight, 539u);
            ASSERT_EQ(request.mStops.size(), 1u);

            const Stop& stop = request.mStops.front();
            EXPECT_TRUE(stop.mSchedule.mFrozen) << "a still place, where `check` freezes the world";
            ASSERT_TRUE(stop.mActions.mCapture.has_value());
            EXPECT_EQ(stop.mActions.mCapture->mFile, out / "seyda-neen-ship.png");
            EXPECT_EQ(stop.mActions.mMapTile, out / "seyda-neen-ship-map.png");
            ASSERT_TRUE(stop.mActions.mDoll.has_value());
            EXPECT_EQ(stop.mActions.mDoll->mFile, out / "seyda-neen-ship-doll.png");

            EXPECT_EQ(stop.mActions.mChecks,
                (std::vector<Check>{ Check::WalkTwice, Check::SurfacesDescribed, Check::LightsPlaced,
                    Check::GroundReaches, Check::GroundStands, Check::LightsNotDoubled, Check::StaticsNotDoubled,
                    Check::GatesAgree, Check::TexturesReadable, Check::RoomsHeld, Check::CameraStands, Check::SkyNamed,
                    Check::FramesOverlap, Check::QueueHeld, Check::Finite }))
                << "a still place under a hold, with no route to cross";

            const HostedRun unheld = planOf(Verb::Check,
                { "--views=seyda-neen-ship", "--hold=false", "--out=" + Files::pathToUnicodeString(out) }, planCheck);
            EXPECT_EQ(unheld.mRequest.mSetup.mRun.mProfile.mStressOverlapMs, 0.0) << "the line's hold is the line's";

            // **A suite's word on the world stands over the run's**: `[streaming]`'s unsettled walk, `[far]`'s thirty
            // cells over the ten framed here, and `--distant-cells` over the suite's, which framing took into the frame
            // already.
            const HostedRun streamed
                = planOf(Verb::Check, { "--suite=streaming", "--out=" + Files::pathToUnicodeString(out) }, planCheck);
            EXPECT_EQ(streamed.mRequest.mSetup.mSettled, std::optional(false));
            EXPECT_EQ(held.mRequest.mSetup.mSettled, std::nullopt) << "a run of views leaves it to the frame clock";
            Framed near;
            near.mSetup.mMirror.mReach.mCells = 10.0f;
            const HostedRun far
                = planOf(Verb::Check, { "--suite=far", "--out=" + Files::pathToUnicodeString(out) }, planCheck, near);
            EXPECT_EQ(far.mRequest.mSetup.mMirror.mReach.mCells, 30.0f);
            EXPECT_EQ(far.mRequest.mSuite, "far");
            const HostedRun named = planOf(Verb::Check,
                { "--suite=far", "--distant-cells=10", "--out=" + Files::pathToUnicodeString(out) }, planCheck, near);
            EXPECT_EQ(named.mRequest.mSetup.mMirror.mReach.mCells, 10.0f) << "the line's reach is the line's";
            const HostedRun own = planOf(Verb::Check,
                { "--views=seyda-neen-ship", "--out=" + Files::pathToUnicodeString(out) }, planCheck, near);
            EXPECT_EQ(own.mRequest.mSetup.mMirror.mReach.mCells, 10.0f) << "a run of views stands at its own";
        }

        /// **A shot's pictures are held to where they came from**: the frame by its hashes where an upscaler
        /// reconstructed it, by its picture where the wavelet composed it and nothing upscaled it; the tile denoised.
        /// Each is named after its place under `--out`, which its hashes go beside.
        TEST_F(RtxPlanTest, aShotsPicturesAreHeldToWhereTheyCameFrom)
        {
            const std::filesystem::path out = TestingOpenMW::currentTestDirPath() / "shot";
            const std::vector<std::string> line{ "--views=seyda-neen-ship", "--map",
                "--out=" + Files::pathToUnicodeString(out) };

            Framed framed;
            framed.mSetup.mRun.mProfile.mUpscale = Rtx::Upscale::Quality;
            framed.mSetup.mRun.mProfile.mReconstruction.mDenoise = true;
            const ShotPlan upscaled = planOf(Verb::Shot, line, planShot, framed);
            EXPECT_EQ(upscaled.mOut, out);
            EXPECT_EQ(upscaled.mRun.mFolders, (std::vector<std::filesystem::path>{ out }));
            EXPECT_FALSE(std::filesystem::exists(out)) << "a plan names its folder, and the run's host makes it";
            ASSERT_EQ(upscaled.mPictures.size(), 2u);
            EXPECT_EQ(upscaled.mPictures[0].mStop, "seyda-neen-ship");
            EXPECT_EQ(upscaled.mPictures[0].mPicture.mFile, "seyda-neen-ship.png");
            EXPECT_EQ(upscaled.mPictures[0].mPicture.mRule, PictureRule::Hashed);
            EXPECT_EQ(upscaled.mPictures[1].mStop, "seyda-neen-ship");
            EXPECT_EQ(upscaled.mPictures[1].mPicture.mFile, "seyda-neen-ship-map.png");
            EXPECT_EQ(upscaled.mPictures[1].mPicture.mRule, PictureRule::Denoised);
            EXPECT_EQ(std::get<Flies>(upscaled.mRun.mRequest.mPurpose).mFiles.mHashes, out / sRunHashes);
            EXPECT_EQ(upscaled.mRun.mRequest.mAgainst, std::filesystem::path());

            Framed native;
            native.mSetup.mRun.mProfile.mUpscale = Rtx::Upscale::Off;
            native.mSetup.mRun.mProfile.mReconstruction.mDenoise = true;
            const ShotPlan composed = planOf(Verb::Shot, line, planShot, native);
            EXPECT_EQ(composed.mPictures[0].mPicture.mRule, PictureRule::Denoised) << "the wavelet composed it";

            native.mSetup.mRun.mProfile.mReconstruction.mDenoise = false;
            EXPECT_EQ(planOf(Verb::Shot, line, planShot, native).mPictures[0].mPicture.mRule, PictureRule::Hashed)
                << "nothing composed it past the trace";
        }

        /// **A stop passed over takes its pictures out of what a shot compares, and no other stop's**: a run of
        /// every view under vanilla passed a Repack room over and then failed for the room's two pictures, which
        /// neither it nor its reference had written.
        TEST_F(RtxPlanTest, aStopPassedOverHasNoPictureToCompare)
        {
            const std::vector<ShotPlan::Asked> asked{
                { "balmora", { "balmora.png", PictureRule::Denoised } },
                { "balmora", { "balmora-map.png", PictureRule::Denoised } },
                { "ember-keep-shafts", { "ember-keep-shafts.png", PictureRule::Denoised } },
                { "ember-keep-shafts", { "ember-keep-shafts-map.png", PictureRule::Denoised } },
                { "vivec", { "vivec.png", PictureRule::Hashed } },
            };
            const auto files = [&](const std::vector<std::string>& passedOver) {
                std::vector<std::string> named;
                for (const WrittenPicture& picture : picturesStood(asked, passedOver))
                    named.push_back(picture.mFile);
                return named;
            };

            EXPECT_EQ(files({}),
                (std::vector<std::string>{ "balmora.png", "balmora-map.png", "ember-keep-shafts.png",
                    "ember-keep-shafts-map.png", "vivec.png" }));
            EXPECT_EQ(files({ "ember-keep-shafts" }),
                (std::vector<std::string>{ "balmora.png", "balmora-map.png", "vivec.png" }));
            EXPECT_EQ(files({ "vivec", "balmora" }),
                (std::vector<std::string>{ "ember-keep-shafts.png", "ember-keep-shafts-map.png" }));
            EXPECT_EQ(files({ "balmora-map" }).size(), 5u) << "a stop is passed over by its name, not a picture's";
            EXPECT_TRUE(files({ "balmora", "ember-keep-shafts", "vivec" }).empty());

            const std::vector<WrittenPicture> kept = picturesStood(asked, std::vector<std::string>{ "balmora" });
            ASSERT_EQ(kept.size(), 3u);
            EXPECT_EQ(kept[2].mRule, PictureRule::Hashed) << "a picture keeps its rule";
        }

        /// **A bench writes and hashes nothing unless asked**, and refuses pictures with nowhere to write them.
        TEST_F(RtxPlanTest, aBenchWritesAndHashesNothingUnlessAsked)
        {
            const HostedRun plain = planOf(Verb::Bench, { "--views=seyda-neen-ship" }, planBench);
            ASSERT_EQ(plain.mRequest.mStops.size(), 1u);
            EXPECT_FALSE(plain.mRequest.mStops.front().mActions.mHash);
            EXPECT_EQ(std::get<Flies>(plain.mRequest.mPurpose).mFiles.mHashes, std::filesystem::path());
            EXPECT_EQ(plain.mRequest.mPictures, std::filesystem::path());
            EXPECT_EQ(plain.mRequest.mUse, FrameUse::Timed);
            const RunIdentity& identity = plain.mRequest.mIdentity;
            EXPECT_TRUE(identity.mBuild.starts_with("OpenMW-RTX ")) << identity.mBuild;
            EXPECT_EQ(identity.mBuild.find('\n'), std::string::npos) << identity.mBuild;
            EXPECT_EQ(identity.mShaders, "shipped");
            EXPECT_EQ(identity.mShadersDigest, Rtx::shippedVulkanShaders().mDigest[0]);
            EXPECT_FALSE(identity.mCensus);
            EXPECT_EQ(
                planOf(Verb::Bench, { "--views=seyda-neen-ship", "--content=a.esm", "--content=b.esp" }, planBench)
                    .mRequest.mIdentity.mContent,
                (std::vector<std::string>{ "a.esm", "b.esp" }));
            EXPECT_TRUE(plain.mFolders.empty()) << "a bench that writes nothing names no folder";
            EXPECT_EQ(plain.mRequest.mSetup.mStandsAtChange, Rtx::HoldTier::Near)
                << "a bench stands what is near at a change and waits for the rest before it measures";

            const std::filesystem::path out = TestingOpenMW::currentTestDirPath() / "bench";
            const HostedRun kept = planOf(Verb::Bench,
                { "--views=seyda-neen-ship", "--pictures", "--out=" + Files::pathToUnicodeString(out) }, planBench);
            EXPECT_TRUE(kept.mRequest.mStops.front().mActions.mHash);
            EXPECT_EQ(std::get<Flies>(kept.mRequest.mPurpose).mFiles.mHashes, out / sRunHashes);
            EXPECT_EQ(kept.mRequest.mPictures, out);
            EXPECT_EQ(kept.mFolders, (std::vector<std::filesystem::path>{ out }));
            const std::filesystem::path times = TestingOpenMW::currentTestDirPath() / "bench-times";
            EXPECT_EQ(planOf(Verb::Bench,
                          { "--views=seyda-neen-ship", "--out=" + Files::pathToUnicodeString(out),
                              "--frame-times=" + Files::pathToUnicodeString(times) },
                          planBench)
                          .mFolders,
                (std::vector<std::filesystem::path>{ out, times }));
            EXPECT_FALSE(std::filesystem::exists(out));
            EXPECT_FALSE(std::filesystem::exists(times));

            try
            {
                planOf(Verb::Bench, { "--views=seyda-neen-ship", "--pictures" }, planBench);
                ADD_FAILURE() << "pictures with nowhere to write them were planned";
            }
            catch (const LineRefused& refused)
            {
                EXPECT_STREQ(refused.what(), "--pictures writes into --out, and no --out was named");
            }
        }

        /// **A run carries what its frame asks of the host, whole**: the groundcover's switch, a window's bounces, the
        /// hang limit and the huge pages' choice reach `runHosted` as the command was framed with them, and a frame
        /// that asks nothing asks nothing of the host.
        TEST_F(RtxPlanTest, aRunCarriesWhatItsFrameAsksOfTheHost)
        {
            Framed framed;
            framed.mAsks = HostAsks{ .mGroundcover = true,
                .mMenuBounces = HostAsks::MenuBounces{ .mIndirectLighting = true, .mBounceRays = 3 },
                .mHangLimit = std::chrono::seconds(7),
                .mHugePages = TransparentHugePages::Off };
            EXPECT_EQ(planOf(Verb::Bench, { "--views=seyda-neen-ship" }, planBench, framed).mAsks, framed.mAsks);
            EXPECT_EQ(planOf(Verb::View, {}, planView, framed).mAsks, framed.mAsks);
            EXPECT_EQ(planOf(Verb::Bench, { "--views=seyda-neen-ship" }, planBench).mAsks, HostAsks{});
        }

        /// **A window runs on the wall, played, until it is closed** or `--frames` have been drawn.
        TEST_F(RtxPlanTest, aWindowRunsOnTheWallUntilItIsClosed)
        {
            const HostedRun open = planOf(Verb::View, {}, planView);
            EXPECT_FALSE(open.mRequest.mSetup.mHeadless) << "a `Framed` is headless until a verb says otherwise";
            EXPECT_EQ(open.mRequest.mStep, std::nullopt);
            EXPECT_TRUE(open.mRequest.mPlayed);
            EXPECT_EQ(open.mRequest.mSetup.mStandsAtChange, Rtx::HoldTier::Near)
                << "a window stands what is near and streams the rest in, as the game does";
            EXPECT_FALSE(std::get<Flies>(open.mRequest.mPurpose).mQuitAtEnd);
            ASSERT_EQ(open.mRequest.mStops.size(), 1u);
            EXPECT_EQ(open.mRequest.mStops.front().mPlace.mName, "seyda-neen-ship") << "where the game starts";
            EXPECT_TRUE(open.mRequest.mStops.front().mSchedule.mSpec.mRun.isUntilClosed());

            const HostedRun counted = planOf(Verb::View, { "--frames=30" }, planView);
            EXPECT_TRUE(std::get<Flies>(counted.mRequest.mPurpose).mQuitAtEnd);
            EXPECT_EQ(counted.mRequest.mStops.front().mSchedule.mSpec.mRun, BenchSpan::frames(30u));
        }

        /// **A tour plans its legs where the world stands, from the map the world gives, and goes on past a leg
        /// that fails**, each leg a track the session follows.
        TEST_F(RtxPlanTest, aTourPlansWhereTheWorldStandsAndGoesOnPastAFailedLeg)
        {
            Framed framed;
            framed.mWindow.mWidth = sTourFrame.mWidth;
            framed.mWindow.mHeight = sTourFrame.mHeight;
            const HostedRun run = planTourOf({ "--every=1" }, framed);
            const SessionRequest& request = run.mRequest;
            EXPECT_TRUE(request.mStops.empty()) << "nothing to fly until the world stands";
            EXPECT_EQ(request.mWhenAStopFails, WhenAStopFails::GoesOn);
            EXPECT_EQ(request.mStep, sStepSeconds);
            EXPECT_EQ(request.mSetup.mSettled, std::optional<bool>(false))
                << "a stated step settled the tour, which streams as the game does";
            EXPECT_EQ(request.mSetup.mWindowPixels, osg::Vec2i(800, 600)) << "the tour's own frame";

            // A player's preloading at the flight's speed: the doors' reach the shipped 1000 units, and 12000 over a
            // running player's 337.5 is 35.6 times, so its one thread becomes 36, held to the ring's 16 cells and to
            // what the processor spares.
            ASSERT_TRUE(run.mPreload.has_value());
            EXPECT_FLOAT_EQ(run.mPreload->mDistance, 1000.0f) << "the doors' reach a player's";
            EXPECT_EQ(request.mSetup.mSteppedExpiry, MWRender::SteppedExpiry::AsTheGame) << "the game's own expiry";
            EXPECT_EQ(run.mPreload->mThreads,
                std::min(16, std::max(1, static_cast<std::int32_t>(std::thread::hardware_concurrency()) - 1)));
            EXPECT_EQ(run.mPreload->mCacheMin, 12) << "the shipped least, so what expired makes room";
            EXPECT_EQ(run.mPreload->mCacheMax, 50)
                << "the grid and its ring, 25, around where the player is and will be";
            EXPECT_EQ(run.mPhysicsThreads, 1) << "the game's threaded physics";
            EXPECT_TRUE(request.mHud) << "the interface over the frame, as a player sees it";
            EXPECT_TRUE(request.mSetup.mInterface);
            EXPECT_EQ(request.mSetup.mStandsAtChange, Rtx::HoldTier::Shown)
                << "a tour alone holds a change for the whole reach";
            EXPECT_EQ(mLine.mFrame.mSize.mWidth, 800u) << "read off a line that names no size";
            EXPECT_EQ(mLine.mFrame.mSize.mHeight, 600u);
            EXPECT_EQ(request.mUse, FrameUse::Timed);
            ASSERT_TRUE(request.mPlanWhereTheWorldStands);

            // Two land legs, the share's one room and the room the suite names, and the first leg again.
            const std::vector<Stop> stops = request.mPlanWhereTheWorldStands(30.0f);
            std::vector<std::string> names;
            names.reserve(stops.size());
            for (const Stop& stop : stops)
                names.push_back(stop.mPlace.mName);
            EXPECT_EQ(names,
                (std::vector<std::string>{ "leg-1-land-0,1", "leg-2-land-10,1", "leg-3-room-Arrille's Tradehouse",
                    "leg-4-room-Balmora, Guild of Mages", "leg-5-closing-0,1" }));
            for (const Stop& stop : stops)
            {
                EXPECT_NE(stop.mSchedule.getTrack(), nullptr) << stop.mPlace.mName << ": the tour's row follows tracks";
                EXPECT_FALSE(stop.mSchedule.mFrozen) << stop.mPlace.mName;
                EXPECT_EQ(stop.mActions.mChecks,
                    (std::vector<Check>{ Check::WalkTwice, Check::SurfacesDescribed, Check::LightsPlaced,
                        Check::GroundReaches, Check::GroundStands, Check::LightsNotDoubled, Check::StaticsNotDoubled,
                        Check::GatesAgree, Check::TexturesReadable, Check::RoomsHeld, Check::Finite }))
                    << stop.mPlace.mName << ": every claim a track can answer";
            }
            EXPECT_EQ(stops.front().mActions.mCovers, std::vector<osg::Vec2i>{ osg::Vec2i(0, 0) });
            ASSERT_TRUE(request.mWatching.has_value());
            EXPECT_TRUE(request.mWatching->mFailOn.empty());
            EXPECT_FALSE(request.mWatching->mPaced);
            EXPECT_EQ(run.mWindow.mFramerateLimit, 0.0f) << "as fast as the card draws";
        }

        /// **A tour fails on the costs its line names, and is held to its step where the line asks**: its frames are
        /// then limited to its rate. A cost, a pace or a leg the line cannot mean is refused.
        TEST_F(RtxPlanTest, aTourIsWatchedAsItsLineAsks)
        {
            const HostedRun failing = planTourOf({ "--fail-on=hitch,growth" });
            EXPECT_EQ(failing.mRequest.mWatching->mFailOn,
                (std::vector<FindingKind>{ FindingKind::Hitch, FindingKind::Growth }));
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { planTourOf({ "--fail-on=stall" }); }),
                "--fail-on names no kind of finding called \"stall\"");

            const HostedRun paced = planTourOf({ "--pace=real" });
            EXPECT_TRUE(paced.mRequest.mWatching->mPaced);
            EXPECT_EQ(paced.mWindow.mFramerateLimit, 60.0f);
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { planTourOf({ "--pace=walk" }); }),
                "--pace=walk is neither card nor real");
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { planTourOf({ "--legs=0" }); }),
                "--legs names leg 0 in \"0\": a tour's legs are counted from one");
        }

        /// **A tour flies the legs its line picks, each under the whole tour's name for it.**
        TEST_F(RtxPlanTest, aTourFliesTheLegsItsLinePicks)
        {
            // A line that names no --every flies every fourth land leg and room, the first of each, and the closing
            // leg: of two land legs and two rooms, the first of each.
            EXPECT_EQ(legsOf(planTourOf({})),
                (std::vector<std::string>{ "leg-1-land-0,1", "leg-3-room-Arrille's Tradehouse", "leg-5-closing-0,1" }));

            const HostedRun later = planTourOf({ "--legs=4-", "--every=1" });
            EXPECT_EQ(later.mRequest.mPlanWhereTheWorldStands(30.0f).front().mPlace.mName,
                "leg-4-room-Balmora, Guild of Mages");

            // The rooms alone, every second of them: the first room, under the whole tour's name.
            const HostedRun rooms = planTourOf({ "--legs=rooms", "--every=2" });
            const std::vector<Stop> roomStops = rooms.mRequest.mPlanWhereTheWorldStands(30.0f);
            ASSERT_EQ(roomStops.size(), 1u);
            EXPECT_EQ(roomStops.front().mPlace.mName, "leg-3-room-Arrille's Tradehouse");

            const HostedRun past = planTourOf({ "--legs=6" });
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { past.mRequest.mPlanWhereTheWorldStands(30.0f); }),
                "--legs names leg 6, past the tour's last, 5");
        }

        /// **A leg's frames are written where `--frame-times` names a folder**, each under its leg's name as a file
        /// holds it, and none written where it names none.
        TEST_F(RtxPlanTest, aToursLegsWriteTheirFramesWhereTheLineNamesAFolder)
        {
            for (const Stop& stop : planTourOf({ "--every=1" }).mRequest.mPlanWhereTheWorldStands(30.0f))
                EXPECT_TRUE(stop.mActions.mFrameTimes.empty()) << stop.mPlace.mName << ": frames written unasked";
            const std::filesystem::path frameTimes = TestingOpenMW::currentTestDirPath() / "frames";
            const HostedRun timed
                = planTourOf({ "--every=1", "--frame-times=" + Files::pathToUnicodeString(frameTimes) });
            std::vector<std::filesystem::path> written;
            for (const Stop& stop : timed.mRequest.mPlanWhereTheWorldStands(30.0f))
                written.push_back(stop.mActions.mFrameTimes);
            EXPECT_EQ(written,
                (std::vector<std::filesystem::path>{ frameTimes / "leg-1-land-0_1.txt",
                    frameTimes / "leg-2-land-10_1.txt", frameTimes / "leg-3-room-Arrille's Tradehouse.txt",
                    frameTimes / "leg-4-room-Balmora_ Guild of Mages.txt", frameTimes / "leg-5-closing-0_1.txt" }));
            EXPECT_EQ(timed.mFolders, (std::vector<std::filesystem::path>{ "tour", frameTimes }))
                << "the tour's own folder, and the one its legs' frame times go into";
            EXPECT_FALSE(std::filesystem::exists(frameTimes)) << "made where the run is hosted, before a leg writes";
        }

        /// **A plan states no path**, so nothing of the last tour's is removed or written over and no folder is made; a
        /// tour flown states its record, its findings and its marks under `--out`.
        TEST_F(RtxPlanTest, aPlannedTourFliesAndWritesNothing)
        {
            const HostedRun planned = planTourOf({ "--plan" });
            EXPECT_TRUE(planned.mRequest.mPlanWhereTheWorldStands(30.0f).empty()) << "--plan flies nothing";
            EXPECT_TRUE(std::holds_alternative<PlansOnly>(planned.mRequest.mPurpose));
            EXPECT_EQ(filesOf(planned.mRequest.mPurpose), nullptr);
            EXPECT_TRUE(quitsAtEnd(planned.mRequest.mPurpose));
            EXPECT_TRUE(planned.mFolders.empty());
            EXPECT_EQ(planned.mRequest.mWatching, std::nullopt);
            EXPECT_EQ(planned.mRequest.mHomePictures, std::filesystem::path());
            const HostedRun flown = planTourOf({});
            const SessionRequest& request = flown.mRequest;
            ASSERT_NE(filesOf(request.mPurpose), nullptr);
            EXPECT_EQ(filesOf(request.mPurpose)->mJson, std::filesystem::path("tour") / "tour.jsonl");
            EXPECT_EQ(filesOf(request.mPurpose)->mHashes, std::filesystem::path());
            EXPECT_TRUE(quitsAtEnd(request.mPurpose));
            EXPECT_EQ(request.mWatching->mFindings, std::filesystem::path("tour") / "findings.txt");
            EXPECT_EQ(request.mHomePictures, std::filesystem::path("tour") / "marks");
        }

        /// **A tour sees ten cells, upscales Balanced, and through the upscaler the game ships**, where a measured run
        /// takes the harness's own quality and FSR: a tour flies what a player plays, in a small frame.
        TEST_F(RtxPlanTest, aTourSeesTenCellsAndUpscalesBalancedThroughTheShippedUpscaler)
        {
            MWRender::RtxSettingValues measured;
            measured.mUpscale = Rtx::Upscale::Quality;
            measured.mUpscaler = Rtx::UpscalerChoice::Fsr;
            measured.mDistantLandCells = 3.0f;
            measured.mViewingDistance = 7168.0f;
            const MWRender::RtxSettingValues toured = touredSettings(mShipped, measured);
            EXPECT_EQ(toured.mUpscale, Rtx::Upscale::Balanced);
            EXPECT_EQ(toured.mUpscaler, Rtx::UpscalerChoice::Dlss);
            EXPECT_EQ(toured.mDistantLandCells, 10.0f);
            EXPECT_EQ(toured.mViewingDistance, 81920.0f) << "ten cells of 8192";
        }

        /// **An empty defaults file is read as one that names nothing**, and a setting asked of it is refused by name.
        TEST(RtxShippedDefaultsTest, anEmptyFileNamesNothing)
        {
            const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "empty-shipped.bin";
            std::ofstream(file, std::ios::binary).flush();
            const ShippedDefaults empty(file);
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { empty.get(Settings::video().mGamma); }),
                "defaults.bin names no [Video] gamma");
        }

        /// **A noise run flies its plan's stops at its suite's places, keeps every picture, and makes its renderer for
        /// the most rays either side traces.** The suite's three places under two rays, against a side of four: the
        /// renderer's count is four, each stop naming its own side's.
        TEST_F(RtxPlanTest, aNoiseRunFliesItsPlanAndTracesTheMostRaysEitherSideDoes)
        {
            const std::filesystem::path out = TestingOpenMW::currentTestDirPath() / "noise";
            Framed framed;
            framed.mSetup.mRun.mProfile.mReconstruction.mSampling.mBounceRays = 2;
            const NoiseRun alone
                = planOf(Verb::Noise, { "--out=" + Files::pathToUnicodeString(out) }, planNoiseRun, framed);
            EXPECT_EQ(alone.mFolder, out);
            EXPECT_EQ(alone.mRun.mFolders, (std::vector<std::filesystem::path>{ out }));
            EXPECT_FALSE(std::filesystem::exists(out));
            EXPECT_EQ(alone.mRun.mRequest.mSuite, "noise");
            EXPECT_TRUE(alone.mRun.mRequest.mKeepsPictures);
            EXPECT_EQ(alone.mRun.mRequest.mSetup.mRun.mProfile.mReconstruction.mSampling.mBounceRays, 2u);
            ASSERT_EQ(alone.mPlan.mSides.size(), 3u);
            EXPECT_EQ(alone.mPlan.mSides[0].mPlace, "seyda-neen-pier");
            EXPECT_EQ(alone.mPlan.mSides[2].mPlace, "balmora-mages-guild");
            EXPECT_TRUE(alone.mPlan.mVersusSides.empty());
            ASSERT_EQ(alone.mRun.mRequest.mStops.size(), alone.mPlan.mStops.size());
            for (std::size_t at = 0; at < alone.mPlan.mStops.size(); ++at)
                EXPECT_EQ(alone.mRun.mRequest.mStops[at].mPlace.mName, alone.mPlan.mStops[at].mPlace.mName);
            for (const Stop& stop : alone.mRun.mRequest.mStops)
                EXPECT_TRUE(stop.mSchedule.mFrozen) << stop.mPlace.mName << ": the verb's row freezes the world";

            const NoiseRun versus = planOf(Verb::Noise,
                { "--out=" + Files::pathToUnicodeString(out), "--views=seyda-neen-pier", "--versus=bounce-rays=4" },
                planNoiseRun, framed);
            EXPECT_EQ(versus.mRun.mRequest.mSuite, "") << "the line named the places";
            EXPECT_EQ(versus.mRun.mRequest.mSetup.mRun.mProfile.mReconstruction.mSampling.mBounceRays, 4u);
            ASSERT_EQ(versus.mPlan.mSides.size(), 1u);
            ASSERT_EQ(versus.mPlan.mVersusSides.size(), 1u);
            // A side is its reference, its bar and the bar's 32 draws, its frame and the frame's 32: 67. The three
            // places' are 201, and the other side of one, whose rays its own reference and bar draw, is 67 again.
            EXPECT_EQ(alone.mPlan.mStops.size(), 201u);
            EXPECT_EQ(versus.mPlan.mStops.size(), 134u);
        }

        /// **A film is its keys' takes, stepped at its own rate, settled and at native under the line's upscaler.**
        /// Two keys a cut apart are two takes, so two stops; the frames go into `frames` under `--out`, which the
        /// plan names and does not make. No keys and no upscaler are each refused.
        TEST_F(RtxPlanTest, aFilmIsItsKeysTakesAtItsOwnStepAndAtNative)
        {
            const std::filesystem::path out = TestingOpenMW::currentTestDirPath() / "film";
            const std::filesystem::path keys = TestingOpenMW::currentTestDirPath() / "film-keys.cfg";
            std::ofstream(keys) << "[one]\ncell = -2,-9\npos = 0, 0, 500\nlook = 0, 1000, 500\n"
                                   "[two]\ncell = -2,-9\npos = 1000, 0, 500\nlook = 1000, 1000, 500\ncut = true\n";
            const std::vector<std::string> line{ "--keys=" + Files::pathToUnicodeString(keys),
                "--out=" + Files::pathToUnicodeString(out) };

            Framed framed;
            framed.mSetup.mRun.mProfile.mUpscaler = Rtx::UpscalerChoice::Fsr;
            framed.mSetup.mRun.mProfile.mUpscale = Rtx::Upscale::Balanced;
            const FilmRun film = planOf(Verb::Film, line, planFilmRun, framed);
            EXPECT_EQ(film.mFrames, out / "frames");
            EXPECT_EQ(film.mRun.mFolders, (std::vector<std::filesystem::path>{ out / "frames" }));
            EXPECT_FALSE(std::filesystem::exists(out));
            ASSERT_EQ(film.mPlan.mTakes.size(), 2u);
            ASSERT_EQ(film.mRun.mRequest.mStops.size(), 2u);
            EXPECT_EQ(film.mRun.mRequest.mStops[0].mPlace.mName, "take-1-one");
            EXPECT_EQ(film.mRun.mRequest.mStops[1].mPlace.mName, "take-2-two");
            EXPECT_NE(film.mRun.mRequest.mStops[0].mSchedule.getTrack(), nullptr) << "the verb's row follows tracks";
            EXPECT_EQ(film.mRun.mRequest.mStep, film.mPlan.mPacing.mStep);
            EXPECT_EQ(film.mRun.mRequest.mSetup.mSettled, true);
            EXPECT_EQ(film.mRun.mRequest.mSetup.mRun.mProfile.mUpscale, sFilmUpscale);
            EXPECT_EQ(film.mPlan.mPacing.mAspect, 1920.0f / 1080.0f);
            EXPECT_EQ(film.mPlan.mPacing.mFieldOfView, 60.0f);

            Framed traced = framed;
            traced.mSetup.mRun.mProfile.mUpscaler = Rtx::UpscalerChoice::Off;
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { planOf(Verb::Film, line, planFilmRun, traced); }),
                "a film is made under an upscaler, at native: name --upscaler=fsr or dlss");
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { planOf(Verb::Film, {}, planFilmRun, framed); }),
                "a film needs --keys=<file>, the keys `view --keys` appends on Home");
        }

        /// **A scene walks every place twice**, and digests it unless `--find` searches it instead.
        TEST_F(RtxPlanTest, aSceneWalksTwiceAndDigestsUnlessItSearches)
        {
            const HostedRun digested = planOf(Verb::Scene, { "--views=seyda-neen-ship" }, planScene);
            ASSERT_EQ(digested.mRequest.mStops.size(), 1u);
            const Actions& actions = digested.mRequest.mStops.front().mActions;
            EXPECT_TRUE(actions.mWalkTwice);
            EXPECT_TRUE(actions.mDigest);
            EXPECT_EQ(digested.mRequest.mStops.front().mSchedule.mSpec.mRun, BenchSpan::frames(1u));

            const HostedRun searched = planOf(Verb::Scene, { "--views=seyda-neen-ship", "--find=fargoth" }, planScene);
            EXPECT_FALSE(searched.mRequest.mStops.front().mActions.mDigest);
            EXPECT_EQ(searched.mRequest.mStops.front().mActions.mFind, "fargoth");
        }
    }
}
