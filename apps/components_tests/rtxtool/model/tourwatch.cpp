#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <apps/openmw/mwrender/rtx/run/framejudge.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/expectations.hpp>
#include <apps/rtxtool/model/finding.hpp>
#include <apps/rtxtool/model/measurewindow.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/tourwatch.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

namespace RtxTool {
namespace {
/// A place that is its leg and its frame, and a count of how often one was read.
struct Places final : FindingPlaces {
    std::uint32_t mRead = 0;

    FindingPlace read(const std::string_view leg, const std::uint32_t frame, const Rtx::AirClock&) override {
        ++mRead;
        return FindingPlace{ .mLeg = std::string(leg), .mFrame = frame };
    }
};

/// What a watched frame reads of the game: the cells the game holds active.
struct World {
    std::array<std::int32_t, 3> mCells{};
    std::vector<const void*> mActive{ mCells.data(), &mCells[1] };

    /// A frame that closed a span of `ms`, most of it the walk's, or one ahead of the measurement; a cell of
    /// its band still to stand, so no frame draws the whole world but one a test says does.
    WatchFrame frame(const std::optional<double> ms) const {
        WatchFrame frame{ .mActiveCells = mActive, .mLack = { .mCellsToStand = 1 } };
        if (ms.has_value()) {
            ClosedSpan span;
            span.mSpend.at(Rtx::Timing::Frame) = *ms;
            span.mSpend.at(Rtx::Timing::Walk) = *ms - 1.0;
            frame.mMeasured = span;
        }
        return frame;
    }
};

const Finding* find(const FindingTable& table, const Vitals::Flag& flag, const std::string_view detail) {
    for (const Finding& finding : table.getFindings()) {
        if (finding.mFlag == &flag && finding.mDetail == detail) {
            return &finding;
        }
    }
    return nullptr;
}

Stop legOf(const std::string_view name) {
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
TEST(RtxTourWatchTest, aColumnIsCoveredByAFrameThatLacksNothingAndACellOutrunSaysWhatItsFramesLacked) {
    World world;
    Places places;
    TourWatch watch(false, Expectations{});
    Stop leg = legOf("leg-1");
    leg.mActions.mCovers = { glm::ivec2(3, 0), glm::ivec2(4, 0), glm::ivec2(5, 0), glm::ivec2(4, 1) };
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

    EXPECT_EQ(
        find(watch.getTable(), sOutrun, "cell 3,0 never stood whole while the player was in its column"), nullptr
    );
    constexpr std::string_view lacking
        = "3 frames in its column, each lacking something: cells on 2, content on 2, and content arriving on "
          "1; at the most 3 cells short, 7 images still being made (0 on their way, 7 come and waiting for "
          "room, not yet asked 0 files, 0 bakes and 0 composites, and 0 made with no room), 5 meshes still "
          "being built (1 with no room, 0 of them of a large class)";
    for (const std::string_view cell : { "4,0", "4,1" }) {
        const Finding* const lacked = find(
            watch.getTable(), sOutrun, std::format("cell {} never stood whole while the player was in its column", cell)
        );
        ASSERT_NE(lacked, nullptr) << cell;
        EXPECT_EQ(lacked->mNote, lacking) << cell;
    }
    const Finding* const unseen
        = find(watch.getTable(), sOutrun, "cell 5,0 never stood whole while the player was in its column");
    ASSERT_NE(unseen, nullptr);
    EXPECT_EQ(unseen->mNote, "no frame stood in its column");
    EXPECT_EQ(watch.getTable().getFindings().size(), 3u);
}

/// **What the game raised is the leg's where it is about no thing or told by time, and its own anywhere else**: placed
/// at its worst where it has a figure, with the cells the game loaded on that frame, and at its first where it has
/// none, counted as often as it was raised. A frame that finds nothing reads no place. A paced run's slow frames are
/// its limiter's, and no finding, where its hitches still are.
TEST(RtxTourWatchTest, whatTheGameRaisedIsPlacedWhereItWasWorst) {
    World world;
    Places places;
    TourWatch watch(false, Expectations{});
    Stop leg = legOf("leg-1");
    watch.begin(leg, WorldStands::Awaited);

    const auto raise = [&](TourWatch& into, const Vitals::Flag& flag, const std::string_view subject,
                           const std::uint64_t times, const double worst, const std::string_view note) {
        const std::array raised{ Vitals::Incident{ .mFlag = &flag,
            .mSubject = std::string(subject),
            .mNote = std::string(note),
            .mTimes = times,
            .mWorst = worst,
            .mFirst = {},
            .mLast = {} } };
        into.take(raised, places);
    };

    watch.frame(world.frame(10.0), places);
    watch.take({}, places);
    EXPECT_EQ(places.mRead, 0u) << "a frame that found nothing read a place";
    EXPECT_TRUE(watch.getTable().getFindings().empty());

    raise(watch, MWRender::sHitch, "led by walk", 1, 30.0, "30.0 ms");
    raise(watch, MWRender::sStandIn, "", 1, 3.0, "3 textures");
    raise(watch, MWRender::sRefused, "a mesh: past a block", 1, 0.0, "");
    world.mActive.push_back(&world.mCells[2]);
    watch.frame(world.frame(60.0), places);
    raise(watch, MWRender::sHitch, "led by walk", 2, 60.0, "60.0 ms");
    raise(watch, MWRender::sStandIn, "", 4, 2.0, "2 textures");
    raise(watch, MWRender::sRefused, "a mesh: past a block", 1, 0.0, "");

    ASSERT_EQ(watch.getTable().getFindings().size(), 3u);
    const Finding* const hitch = find(watch.getTable(), MWRender::sHitch, "led by walk on leg-1");
    ASSERT_NE(hitch, nullptr);
    EXPECT_EQ(hitch->mCount, 3u);
    EXPECT_EQ(hitch->mWorst, 60.0);
    EXPECT_EQ(hitch->mPlace.mFrame, 2u);
    EXPECT_EQ(hitch->mPlace.mCellsLoaded, 1u);
    EXPECT_EQ(hitch->mNote, "60.0 ms");
    const Finding* const standIn = find(watch.getTable(), MWRender::sStandIn, "leg-1");
    ASSERT_NE(standIn, nullptr);
    EXPECT_EQ(standIn->mCount, 5u);
    EXPECT_EQ(standIn->mPlace.mFrame, 1u);
    EXPECT_EQ(standIn->mPlace.mCellsLoaded, 0u);
    EXPECT_EQ(standIn->mNote, "3 textures");
    const Finding* const refused = find(watch.getTable(), MWRender::sRefused, "a mesh: past a block");
    ASSERT_NE(refused, nullptr);
    EXPECT_EQ(refused->mCount, 2u);
    EXPECT_EQ(refused->mPlace.mFrame, 1u);

    // Past the last frame of a leg, where the game may be gone.
    NoPlaces none;
    const FindingPlace place = none.read("leg-7", 12, {});
    EXPECT_EQ(place.mLeg, "leg-7");
    EXPECT_EQ(place.mFrame, 12u);
    EXPECT_FALSE(place.mStood.mStand.mEye.has_value());

    TourWatch paced(true, Expectations{});
    paced.begin(legOf("leg-2"), WorldStands::Awaited);
    paced.frame(world.frame(40.0), places);
    raise(paced, MWRender::sSlowFrames, "led by walk", 1, 20.0, "");
    raise(paced, MWRender::sHitch, "led by walk", 1, 40.0, "");
    ASSERT_EQ(paced.getTable().getFindings().size(), 1u);
    EXPECT_NE(find(paced.getTable(), MWRender::sHitch, "led by walk on leg-2"), nullptr);
}

/// **A leg's streaming is judged as it showed**: a cell adopted inside the reach before the leg first stood
/// whole is the cut's, and the two after it are pops, placed at the first; of four measured frames, a demanded
/// mesh stood nothing on two and three textures rose a level on one; two crossings held 30 and 50 ms, placed at
/// the longer. Another leg counts from nothing.
TEST(RtxTourWatchTest, aLegsStreamingIsJudgedAsItShowed) {
    World world;
    Places places;
    TourWatch watch(false, Expectations{});
    const Stop leg = legOf("leg-1");
    watch.begin(leg, WorldStands::Awaited);

    WatchFrame cut = world.frame(std::nullopt);
    cut.mCellsAdoptedInReach = 5;
    watch.frame(cut, places);
    WatchFrame whole = world.frame(std::nullopt);
    whole.mLack = {};
    // Held 30 ms with nothing near lacking, for a hand-over that did more than place.
    whole.mHeldAtCrossing = Rtx::CrossingHold{
        .mMs = 30.0, .mNearMs = 0.0, .mCovers = 2, .mLacked = Rtx::WorldLack{ .mArriving = true }, .mNearLacked = {}
    };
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
        { std::pair{ 0u, 0u }, std::pair{ 4u, 0u }, std::pair{ 1u, 3u }, std::pair{ 0u, 0u } }) {
        WatchFrame frame = world.frame(10.0);
        frame.mLack.mMissing.mMeshes = meshes;
        frame.mLevelSteps = steps;
        watch.frame(frame, places);
    }
    watch.endLeg(leg, BenchPlace{}, {}, places);

    const Finding* const pop = find(watch.getTable(), sPop, "leg-1");
    ASSERT_NE(pop, nullptr);
    EXPECT_EQ(pop->mNote, "2 cells adopted inside the drawn reach after the leg stood whole");
    EXPECT_EQ(pop->mPlace.mFrame, 3u);
    const Finding* const late = find(watch.getTable(), sLateStand, "leg-1");
    ASSERT_NE(late, nullptr);
    EXPECT_EQ(late->mNote, "2 of 4 measured frames drew a placement whose mesh stood nothing");
    EXPECT_EQ(late->mPlace.mFrame, 5u);
    const Finding* const step = find(watch.getTable(), sLevelStep, "leg-1");
    ASSERT_NE(step, nullptr);
    EXPECT_EQ(step->mNote, "3 textures raised a level in view over the measured frames");
    EXPECT_EQ(step->mPlace.mFrame, 6u);
    const Finding* const held = find(watch.getTable(), sHeldAtCrossing, "leg-1");
    ASSERT_NE(held, nullptr);
    EXPECT_EQ(
        held->mNote,
        "2 crossings held for their band, 80 ms in all; the longest lacked 1 cells short, 9 images still being "
        "made (9 on their way, 0 come and waiting for room, not yet asked 0 files, 0 bakes and 0 composites, "
        "and "
        "0 made with no room) over 3 covered frames; 1 of them 35 ms for what is near, the longest 35.0 ms for "
        "2 "
        "meshes still being built (0 with no room, 0 of them of a large class)"
    );
    EXPECT_EQ(held->mWorst, 50.0);
    EXPECT_EQ(held->mPlace.mFrame, 3u) << "the longer";

    const Stop next = legOf("leg-2");
    watch.begin(next, WorldStands::Awaited);
    WatchFrame again = world.frame(10.0);
    again.mCellsAdoptedInReach = 1;
    watch.frame(again, places);
    watch.endLeg(next, BenchPlace{}, {}, places);
    EXPECT_EQ(find(watch.getTable(), sPop, "leg-2"), nullptr) << "not yet whole in its own leg";

    // **A leg that goes on from the last stands whole from its first frame**, so what comes in there is a pop.
    const Stop joined = legOf("leg-3");
    watch.begin(joined, WorldStands::Already);
    watch.frame(again, places);
    watch.endLeg(joined, BenchPlace{}, {}, places);
    const Finding* const atOnce = find(watch.getTable(), sPop, "leg-3");
    ASSERT_NE(atOnce, nullptr);
    EXPECT_EQ(atOnce->mNote, "1 cells adopted inside the drawn reach after the leg stood whole");
    EXPECT_EQ(atOnce->mPlace.mFrame, 1u);
}

/// **A kernel that stored a value not finite, a leg that failed and the watcher's mark are findings**, each at the
/// frame of its leg it was met on.
TEST(RtxTourWatchTest, aKernelAFailedLegAndAMarkAreFindingsWhereTheyWereMet) {
    World world;
    Places places;
    TourWatch watch(false, Expectations{});
    watch.begin(legOf("leg-1"), WorldStands::Awaited);

    watch.frame(world.frame(std::nullopt), places);
    const std::array<Rtx::NotFiniteStores, 1> stored{ Rtx::NotFiniteStores{
        .mKernel = "trace.rgen", .mStores = 3, .mFirst = std::nullopt } };
    WatchFrame second = world.frame(std::nullopt);
    second.mNotFinite = stored;
    watch.frame(second, places);

    const Finding* const kernel = find(watch.getTable(), sNotFinite, "trace.rgen");
    ASSERT_NE(kernel, nullptr);
    EXPECT_EQ(kernel->mPlace.mLeg, "leg-1");
    EXPECT_EQ(kernel->mPlace.mFrame, 2u);

    watch.mark(places);
    watch.failLeg(legOf("leg-1"), "the world stalled", places);
    EXPECT_NE(find(watch.getTable(), sMark, "marked on frame 2 of leg-1"), nullptr);
    EXPECT_NE(find(watch.getTable(), sLegFailed, "leg-1: the world stalled"), nullptr);
    EXPECT_EQ(watch.getTable().getFindings().size(), 3u);
}
} // namespace
} // namespace RtxTool
