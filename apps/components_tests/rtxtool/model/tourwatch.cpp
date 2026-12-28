#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>

#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/expectations.hpp>
#include <apps/rtxtool/model/finding.hpp>
#include <apps/rtxtool/model/findingkind.hpp>
#include <apps/rtxtool/model/measurewindow.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/tourwatch.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/residency/residency.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/world/frameworld.hpp>

namespace RtxTool
{
    namespace
    {
        /// A place that is its leg and its frame, and a count of how often one was read.
        struct Places final : FindingPlaces
        {
            std::uint32_t mRead = 0;

            FindingPlace read(const std::string_view leg, const std::uint32_t frame, const Rtx::AirClock&) override
            {
                ++mRead;
                return FindingPlace{ .mLeg = std::string(leg), .mFrame = frame };
            }
        };

        /// What a watched frame reads of the game: a scene and the cells the game holds active.
        struct World
        {
            Rtx::SceneIdentities mIdentities;
            Rtx::SceneDesc mScene{ mIdentities };
            std::array<std::int32_t, 3> mCells{};
            std::vector<const void*> mActive{ mCells.data(), &mCells[1] };

            /// A frame that closed a span of `ms`, most of it the walk's, or one ahead of the measurement; a cell of
            /// its band still to stand, so no frame draws the whole world but one a test says does.
            WatchFrame frame(const std::optional<double> ms) const
            {
                WatchFrame frame{ .mScene = mScene, .mActiveCells = mActive, .mLack = { .mCellsToStand = 1 } };
                if (ms.has_value())
                {
                    ClosedSpan span;
                    span.mSpend.at(Rtx::Timing::Frame) = *ms;
                    span.mSpend.at(Rtx::Timing::Walk) = *ms - 1.0;
                    frame.mMeasured = span;
                }
                return frame;
            }
        };

        const Finding* find(const FindingTable& table, const FindingKind kind, const std::string_view detail)
        {
            for (const Finding& finding : table.getFindings())
                if (finding.mKind == kind && finding.mDetail == detail)
                    return &finding;
            return nullptr;
        }

        Stop legOf(const std::string_view name)
        {
            Stop stop;
            stop.mPlace.mName = name;
            return stop;
        }

        /// **A column is covered by a frame that lacks nothing, whether or not content arrived on it, and a cell
        /// outrun says what its column's frames lacked**: a leg covering a cell of columns 3, 4 and 5. Two frames stand
        /// in column 3: one with four cells to stand, and one that lacks nothing while content arrives on it, which
        /// covers the cell. Three stand in column 4 and each lacks something: three cells to stand; two cells and
        /// seven textures come and waiting for room; and five meshes standing nothing, one for room, as content
        /// arrives. Its cell's fault counts them: cells on two frames, content on two, content arriving on one, and
        /// the most of each: three cells, seven textures, five meshes. No frame stands in column 5, and its cell says
        /// so; a frame in column 9, which the leg does not cover, is nobody's.
        TEST(RtxTourWatchTest, aColumnIsCoveredByAFrameThatLacksNothingAndACellOutrunSaysWhatItsFramesLacked)
        {
            World world;
            Places places;
            TourWatch watch(1.0f / 60.0f, false, Expectations{});
            Stop leg = legOf("leg-1");
            leg.mActions.mCovers = { osg::Vec2i(3, 0), osg::Vec2i(4, 0), osg::Vec2i(5, 0), osg::Vec2i(4, 1) };
            watch.begin(leg, WorldStands::Awaited);

            const auto stand = [&](const std::int32_t column, const Rtx::WorldLack& lack) {
                WatchFrame frame = world.frame(std::nullopt);
                frame.mStandingColumn = column;
                frame.mLack = lack;
                watch.frame(frame, places);
            };
            stand(3, { .mCellsToStand = 4 });
            stand(3, { .mArriving = true });
            stand(4, { .mCellsToStand = 3 });
            stand(4, { .mCellsToStand = 2, .mMissing = { .mArrived = 7 } });
            stand(4, { .mMissing = { .mMeshes = 5, .mMeshesForRoom = 1 }, .mArriving = true });
            stand(9, {});
            watch.endLeg(leg, BenchPlace{}, {}, places);

            EXPECT_EQ(find(watch.getTable(), FindingKind::Outrun,
                          "cell 3,0 never stood whole while the player was in its column"),
                nullptr);
            constexpr std::string_view lacking
                = "3 frames in its column, each lacking something: cells on 2, content on 2, and content arriving on "
                  "1; at the most 3 cells short, 7 images still being made (0 on their way, 7 come and waiting for "
                  "room, not yet asked 0 files, 0 bakes and 0 composites, and 0 made with no room), 5 meshes still "
                  "being built (1 with no room, 0 of them of a large class)";
            for (const std::string_view cell : { "4,0", "4,1" })
            {
                const Finding* const lacked = find(watch.getTable(), FindingKind::Outrun,
                    std::format("cell {} never stood whole while the player was in its column", cell));
                ASSERT_NE(lacked, nullptr) << cell;
                EXPECT_EQ(lacked->mNote, lacking) << cell;
            }
            const Finding* const unseen = find(
                watch.getTable(), FindingKind::Outrun, "cell 5,0 never stood whole while the player was in its column");
            ASSERT_NE(unseen, nullptr);
            EXPECT_EQ(unseen->mNote, "no frame stood in its column");
            EXPECT_EQ(watch.getTable().getFindings().size(), 3u);
        }

        /// **A slow frame is one over the step, and a hitch one over it that took half as long again as the frame
        /// before**: under a step of a sixtieth, 16.7 ms, the measured spans 10, 10, 30, 31, 60 and 10 hold three
        /// slow frames and two hitches, 30 after 10 and 60 after 31, counted as one finding at the worst of them with
        /// the cell the game made active on it; 31 after 30 is slow and no hitch. A frame ahead of the measurement
        /// is judged for neither, and a frame that finds nothing reads no place. The leg's end adds the slow frames
        /// as one finding, and the cell it covers that no frame stood whole in the column of.
        TEST(RtxTourWatchTest, aHitchIsASlowFrameHalfAsLongAgainAsTheFrameBefore)
        {
            World world;
            Places places;
            TourWatch watch(1.0f / 60.0f, false, Expectations{});
            Stop leg = legOf("leg-1");
            leg.mActions.mCovers = { osg::Vec2i(3, 0), osg::Vec2i(4, 0) };
            watch.begin(leg, WorldStands::Awaited);

            watch.frame(world.frame(std::nullopt), places);
            watch.frame(world.frame(10.0), places);
            WatchFrame whole = world.frame(10.0);
            whole.mLack = {};
            whole.mStandingColumn = 3;
            watch.frame(whole, places);
            EXPECT_EQ(places.mRead, 0u) << "a frame that found nothing read a place";
            EXPECT_TRUE(watch.getTable().getFindings().empty());

            watch.frame(world.frame(30.0), places);
            watch.frame(world.frame(31.0), places);
            world.mActive.push_back(&world.mCells[2]);
            WatchFrame crossed = world.frame(60.0);
            crossed.mHeldAtCrossing = Rtx::CrossingHold{ .mMs = 22.5, .mNearMs = 0.0, .mCovers = 2 };
            watch.frame(crossed, places);
            watch.frame(world.frame(10.0), places);

            ASSERT_EQ(watch.getTable().getFindings().size(), 1u);
            const Finding* const hitch = find(watch.getTable(), FindingKind::Hitch, "led by walk on leg-1");
            ASSERT_NE(hitch, nullptr);
            EXPECT_EQ(hitch->mCount, 2u);
            EXPECT_DOUBLE_EQ(hitch->mWorstMs, 60.0);
            EXPECT_EQ(hitch->mPlace.mFrame, 6u);
            EXPECT_TRUE(hitch->mNote.starts_with(
                "60.0 ms after 31.0, the game loading 1 cells, its crossing held 22.5 ms: 0 meshes arrived, "))
                << hitch->mNote;

            watch.endLeg(leg, BenchPlace{}, {}, places);
            const Finding* const slow = find(watch.getTable(), FindingKind::SlowFrames, "leg-1");
            ASSERT_NE(slow, nullptr);
            EXPECT_EQ(slow->mNote, "3 of 6 frames over the 16.7 ms budget") << "the figures apart from what it is";
            EXPECT_DOUBLE_EQ(slow->mWorstMs, 60.0);
            EXPECT_EQ(slow->mPlace.mFrame, 6u);
            EXPECT_NE(find(watch.getTable(), FindingKind::Outrun,
                          "cell 4,0 never stood whole while the player was in its column"),
                nullptr);
            EXPECT_NE(find(watch.getTable(), FindingKind::HeldAtCrossing, "leg-1"), nullptr);
            EXPECT_EQ(watch.getTable().getFindings().size(), 4u) << "the cell the player stood whole in was outrun";

            // **A paced run's slow frames are its limiter's**, and no finding; its hitches are still hitches. The
            // next leg counts from nothing.
            TourWatch paced(1.0f / 60.0f, true, Expectations{});
            paced.begin(legOf("leg-2"), WorldStands::Awaited);
            paced.frame(world.frame(10.0), places);
            paced.frame(world.frame(40.0), places);
            paced.endLeg(legOf("leg-2"), BenchPlace{}, {}, places);
            ASSERT_EQ(paced.getTable().getFindings().size(), 1u);
            EXPECT_NE(find(paced.getTable(), FindingKind::Hitch, "led by walk on leg-2"), nullptr);
        }

        /// **A leg's residency is judged as it was measured**: of five measured frames under the step, two drew a
        /// stand-in, three at the most, a finding placed at the first; a demanded texture below its want for
        /// `sBelowWantFramesMost` measured frames on end is none, and one frame more is one, placed where the run
        /// passed the bound; a frame ahead of the measurement counts for neither. The leg's most starved two textures
        /// and a mesh. Another leg counts from nothing.
        TEST(RtxTourWatchTest, aLegsResidencyIsJudgedAsItWasMeasured)
        {
            World world;
            Places places;
            TourWatch watch(1.0f / 60.0f, false, Expectations{});
            const Stop leg = legOf("leg-1");
            watch.begin(leg, WorldStands::Awaited);

            WatchFrame ahead = world.frame(std::nullopt);
            ahead.mLack.mMissing.mAsked = 9;
            ahead.mBelowWant = 1;
            watch.frame(ahead, places);
            // The third frame's three are one asked and two the feed deferred: a stand-in drawn either way.
            for (const std::uint32_t standIns : { 0u, 3u, 0u, 1u, 0u })
            {
                WatchFrame frame = world.frame(10.0);
                frame.mLack.mMissing.mAsked = std::min(standIns, 1u);
                frame.mLack.mDeferred = standIns - std::min(standIns, 1u);
                watch.frame(frame, places);
            }
            for (std::uint32_t at = 0; at < sBelowWantFramesMost; ++at)
            {
                WatchFrame frame = world.frame(10.0);
                frame.mBelowWant = 2;
                watch.frame(frame, places);
            }
            BenchPlace place;
            Rtx::ResidencyReport starved;
            starved.mStarvedTextures = 2;
            starved.mStarvedStructures = 1;
            place.mPeak.mResidency.take(starved, Rtx::SceneLack{});
            watch.endLeg(leg, place, {}, places);
            const Finding* const standIn = find(watch.getTable(), FindingKind::StandInDrawn, "leg-1");
            ASSERT_NE(standIn, nullptr);
            EXPECT_EQ(standIn->mNote, "2 of 125 measured frames drew a stand-in, 3 textures at the most");
            EXPECT_EQ(standIn->mPlace.mFrame, 3u);
            EXPECT_EQ(find(watch.getTable(), FindingKind::BelowWant, "leg-1"), nullptr) << "a run at the bound";
            EXPECT_NE(find(watch.getTable(), FindingKind::Starved,
                          "leg-1: 2 textures and 1 meshes fitted nowhere at their floors, at the most"),
                nullptr);

            const Stop next = legOf("leg-2");
            watch.begin(next, WorldStands::Awaited);
            for (std::uint32_t at = 0; at <= sBelowWantFramesMost; ++at)
            {
                WatchFrame frame = world.frame(10.0);
                frame.mBelowWant = 1;
                watch.frame(frame, places);
            }
            watch.endLeg(next, BenchPlace{}, {}, places);
            const Finding* const below = find(watch.getTable(), FindingKind::BelowWant, "leg-2");
            ASSERT_NE(below, nullptr);
            EXPECT_EQ(below->mNote, "a shown texture below its want for 121 measured frames on end");
            EXPECT_EQ(below->mPlace.mFrame, 121u);
            EXPECT_EQ(find(watch.getTable(), FindingKind::StandInDrawn, "leg-2"), nullptr) << "counted from nothing";
        }

        /// **A leg's streaming is judged as it showed**: a cell adopted inside the reach before the leg first stood
        /// whole is the cut's, and the two after it are pops, placed at the first; of four measured frames, a demanded
        /// mesh stood nothing on two and three textures rose a level on one; two crossings held 30 and 50 ms, placed at
        /// the longer. Another leg counts from nothing.
        TEST(RtxTourWatchTest, aLegsStreamingIsJudgedAsItShowed)
        {
            World world;
            Places places;
            TourWatch watch(1.0f / 60.0f, false, Expectations{});
            const Stop leg = legOf("leg-1");
            watch.begin(leg, WorldStands::Awaited);

            WatchFrame cut = world.frame(std::nullopt);
            cut.mCellsAdoptedInReach = 5;
            watch.frame(cut, places);
            WatchFrame whole = world.frame(std::nullopt);
            whole.mLack = {};
            // Held 30 ms with nothing near lacking, for a hand-over that did more than place.
            whole.mHeldAtCrossing = Rtx::CrossingHold{ .mMs = 30.0,
                .mNearMs = 0.0,
                .mCovers = 2,
                .mLacked = Rtx::WorldLack{ .mArriving = true },
                .mNearLacked = {} };
            watch.frame(whole, places);
            WatchFrame popped = world.frame(std::nullopt);
            popped.mCellsAdoptedInReach = 2;
            // And 50 ms, 35 of them for the two meshes near that its first covered frame lacked, of the cell and the
            // nine images the whole reach did.
            popped.mHeldAtCrossing = Rtx::CrossingHold{ .mMs = 50.0,
                .mNearMs = 35.0,
                .mCovers = 3,
                .mLacked = Rtx::WorldLack{ .mCellsToStand = 1, .mMissing = Rtx::MissingResidents{ .mAsked = 9 } },
                .mNearLacked = Rtx::WorldLack{ .mMissing = Rtx::MissingResidents{ .mMeshes = 2 } } };
            watch.frame(popped, places);
            for (const auto& [meshes, steps] :
                { std::pair{ 0u, 0u }, std::pair{ 4u, 0u }, std::pair{ 1u, 3u }, std::pair{ 0u, 0u } })
            {
                WatchFrame frame = world.frame(10.0);
                frame.mLack.mMissing.mMeshes = meshes;
                frame.mLevelSteps = steps;
                watch.frame(frame, places);
            }
            watch.endLeg(leg, BenchPlace{}, {}, places);

            const Finding* const pop = find(watch.getTable(), FindingKind::Pop, "leg-1");
            ASSERT_NE(pop, nullptr);
            EXPECT_EQ(pop->mNote, "2 cells adopted inside the drawn reach after the leg stood whole");
            EXPECT_EQ(pop->mPlace.mFrame, 3u);
            const Finding* const late = find(watch.getTable(), FindingKind::LateStand, "leg-1");
            ASSERT_NE(late, nullptr);
            EXPECT_EQ(late->mNote, "2 of 4 measured frames drew a placement whose mesh stood nothing");
            EXPECT_EQ(late->mPlace.mFrame, 5u);
            const Finding* const step = find(watch.getTable(), FindingKind::LevelStep, "leg-1");
            ASSERT_NE(step, nullptr);
            EXPECT_EQ(step->mNote, "3 textures raised a level in view over the measured frames");
            EXPECT_EQ(step->mPlace.mFrame, 6u);
            const Finding* const held = find(watch.getTable(), FindingKind::HeldAtCrossing, "leg-1");
            ASSERT_NE(held, nullptr);
            EXPECT_EQ(held->mNote,
                "2 crossings held for their band, 80 ms in all; the longest lacked 1 cells short, 9 images still being "
                "made (9 on their way, 0 come and waiting for room, not yet asked 0 files, 0 bakes and 0 composites, "
                "and "
                "0 made with no room) over 3 covered frames; 1 of them 35 ms for what is near, the longest 35.0 ms for "
                "2 "
                "meshes still being built (0 with no room, 0 of them of a large class)");
            EXPECT_EQ(held->mWorstMs, 50.0);
            EXPECT_EQ(held->mPlace.mFrame, 3u) << "the longer";

            const Stop next = legOf("leg-2");
            watch.begin(next, WorldStands::Awaited);
            WatchFrame again = world.frame(10.0);
            again.mCellsAdoptedInReach = 1;
            watch.frame(again, places);
            watch.endLeg(next, BenchPlace{}, {}, places);
            EXPECT_EQ(find(watch.getTable(), FindingKind::Pop, "leg-2"), nullptr) << "not yet whole in its own leg";

            // **A leg that goes on from the last stands whole from its first frame**, so what comes in there is a pop.
            const Stop joined = legOf("leg-3");
            watch.begin(joined, WorldStands::Already);
            watch.frame(again, places);
            watch.endLeg(joined, BenchPlace{}, {}, places);
            const Finding* const atOnce = find(watch.getTable(), FindingKind::Pop, "leg-3");
            ASSERT_NE(atOnce, nullptr);
            EXPECT_EQ(atOnce->mNote, "1 cells adopted inside the drawn reach after the leg stood whole");
            EXPECT_EQ(atOnce->mPlace.mFrame, 1u);
        }

        /// **What the content gave that the renderer refused is a finding a refusal, by its kind, its name and why**,
        /// met once however many frames follow it, and so is a kernel that stored a value not finite, a leg that failed
        /// and the watcher's mark, each at the frame of its leg it was met on.
        TEST(RtxTourWatchTest, aRefusalAKernelAFailedLegAndAMarkAreFindingsWhereTheyWereMet)
        {
            World world;
            Places places;
            TourWatch watch(1.0f / 60.0f, false, Expectations{});
            watch.begin(legOf("leg-1"), WorldStands::Awaited);

            world.mScene.refusals().refuse(Rtx::Refused::Texture, "textures/tx_a.dds", "no file");
            watch.frame(world.frame(std::nullopt), places);
            watch.frame(world.frame(std::nullopt), places);
            world.mScene.refusals().refuse(Rtx::Refused::Mesh, "", "past a block");
            const std::array<Rtx::NotFiniteStores, 1> stored{ Rtx::NotFiniteStores{
                .mKernel = "trace.rgen", .mStores = 3, .mFirst = std::nullopt } };
            WatchFrame third = world.frame(std::nullopt);
            third.mNotFinite = stored;
            watch.frame(third, places);

            const Finding* const texture
                = find(watch.getTable(), FindingKind::Refused, "a texture \"textures/tx_a.dds\": no file");
            ASSERT_NE(texture, nullptr);
            EXPECT_EQ(texture->mCount, 1u);
            EXPECT_EQ(texture->mPlace.mFrame, 1u);
            const Finding* const mesh = find(watch.getTable(), FindingKind::Refused, "a mesh: past a block");
            ASSERT_NE(mesh, nullptr);
            EXPECT_EQ(mesh->mPlace.mFrame, 3u);
            const Finding* const kernel = find(watch.getTable(), FindingKind::NotFinite, "trace.rgen");
            ASSERT_NE(kernel, nullptr);
            EXPECT_EQ(kernel->mPlace.mLeg, "leg-1");

            watch.mark(places);
            watch.failLeg(legOf("leg-1"), "the world stalled", places);
            EXPECT_NE(find(watch.getTable(), FindingKind::Mark, "marked on frame 3 of leg-1"), nullptr);
            EXPECT_NE(find(watch.getTable(), FindingKind::LegFailed, "leg-1: the world stalled"), nullptr);
            EXPECT_EQ(watch.getTable().getFindings().size(), 5u);

            // The same texture refused for another reason is another finding.
            world.mScene.refusals().refuse(Rtx::Refused::Texture, "textures/tx_a.dds", "its side is past the device's");
            watch.frame(world.frame(std::nullopt), places);
            EXPECT_NE(find(watch.getTable(), FindingKind::Refused,
                          "a texture \"textures/tx_a.dds\": its side is past the device's"),
                nullptr);
            EXPECT_EQ(watch.getTable().getFindings().size(), 6u);
        }
    }
}
