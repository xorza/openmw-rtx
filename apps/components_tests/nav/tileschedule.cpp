#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <components/nav/navigator/tileschedule.hpp>
#include <components/nav/tile/tilearea.hpp>

namespace Nav {
namespace {
using namespace std::chrono_literals;

const TileRange sEverywhere{ .mBegin = { -1000, -1000 }, .mEnd = { 1000, 1000 } };
constexpr TimePoint sNow = TimePoint(1h);

struct NavTileScheduleTest : testing::Test {
    TileScheduleSettings mSettings{ .mReach = { .mSquared = 25 }, .mRequiredDistance = 2, .mUpdateInterval = 50ms };
    TileSchedule mSchedule{ mSettings };

    void SetUp() override { moveTo({ 0, 0 }); }

    void moveTo(const TilePosition& centre) {
        mSchedule.setArea({ .mCentre = centre, .mReach = mSettings.mReach, .mLoaded = sEverywhere });
    }

    std::vector<TilePosition> takeAll(const TimePoint now) {
        std::vector<TilePosition> taken;
        while (const std::optional<TileJob> job = mSchedule.take(now)) {
            taken.push_back(job->mTile);
        }
        return taken;
    }
};

/// Those a wait stands on, nearer than 2 by the axes' sum, are first, and each kind goes by the distance.
TEST_F(NavTileScheduleTest, whatAWaitStandsOnIsFirstAndThenTheNearest) {
    mSchedule.post({ 3, 0 }, 1, 1, sNow);
    mSchedule.post({ 0, 0 }, 1, 0, sNow);
    mSchedule.post({ 1, 1 }, 1, 1, sNow);
    mSchedule.post({ 0, 1 }, 1, 1, sNow);
    EXPECT_EQ(takeAll(sNow), (std::vector<TilePosition>{ { 0, 1 }, { 0, 0 }, { 1, 1 }, { 3, 0 } }));
}

/// **A tile that is there is built again no more often than the interval, and one that is not at once.**
TEST_F(NavTileScheduleTest, aTileIsBuiltAgainAfterItsInterval) {
    const TilePosition tile(2, 2);
    const auto takeAndFinish = [&](const TimePoint now) {
        const std::optional<TileJob> job = mSchedule.take(now);
        if (job.has_value()) {
            mSchedule.finish(*job, ~SizeMask{ 1 });
        }
        return job.has_value();
    };
    mSchedule.post(tile, 1, 1, sNow);
    EXPECT_TRUE(takeAndFinish(sNow));
    mSchedule.post(tile, 1, 0, sNow);
    EXPECT_TRUE(takeAndFinish(sNow)) << "the first time it is built again";

    mSchedule.post(tile, 1, 0, sNow);
    EXPECT_FALSE(takeAndFinish(sNow + 10ms));
    EXPECT_EQ(mSchedule.getNextDue(), sNow + 50ms);
    EXPECT_EQ(mSchedule.getStats(sNow + 10ms).mDelayed, 1u);
    EXPECT_FALSE(takeAndFinish(sNow + 50ms - 1ns));
    EXPECT_TRUE(takeAndFinish(sNow + 50ms));

    mSchedule.post(tile, 1, 0, sNow);
    mSchedule.post(tile, 3, 2, sNow);
    const std::optional<TileJob> job = mSchedule.take(sNow + 61ms);
    ASSERT_TRUE(job.has_value()) << "a mesh lacks it";
    EXPECT_EQ(job->mSizes, 3u) << "and one job does for both";
}

/// **A tile whose ground a job took away is lacking from then on, and what was posted meanwhile is due at once**, with
/// no wait to ask for it.
TEST_F(NavTileScheduleTest, aTileThatCameToLackItsGroundIsDueAtOnce) {
    const TilePosition tile(1, 0);
    mSchedule.post(tile, 1, 0, sNow);
    const std::optional<TileJob> first = mSchedule.take(sNow);
    ASSERT_TRUE(first.has_value());
    mSchedule.post(tile, 1, 0, sNow);
    mSchedule.finish(*first, 1);
    EXPECT_LE(mSchedule.getNextDue(), sNow);
    EXPECT_TRUE(mSchedule.take(sNow).has_value());
}

/// **What is posted while its tile is at work waits for that job, and is done by one.**
TEST_F(NavTileScheduleTest, aTileIsAtWorkOnceAndNothingPostedMeanwhileIsForgotten) {
    const TilePosition tile(1, 0);
    mSchedule.post(tile, 1, 1, sNow);
    const std::optional<TileJob> first = mSchedule.take(sNow);
    ASSERT_TRUE(first.has_value());
    mSchedule.post(tile, 1, 1, sNow);
    mSchedule.post(tile, 2, 2, sNow);
    EXPECT_EQ(mSchedule.take(sNow), std::nullopt);
    EXPECT_EQ(mSchedule.getNextDue(), std::nullopt);
    EXPECT_FALSE(mSchedule.isIdle());

    mSchedule.finish(*first, ~SizeMask{ 1 });
    const std::optional<TileJob> second = mSchedule.take(sNow);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->mSizes, 3u);
    mSchedule.finish(*second, ~SizeMask{ 3 });
    EXPECT_TRUE(mSchedule.isIdle());
}

/// A tile a wait stands on is counted once, at work or waiting or both.
TEST_F(NavTileScheduleTest, aWaitStandsOnTheNearTilesThatAreLacking) {
    mSchedule.post({ 0, 0 }, 1, 1, sNow);
    mSchedule.post({ 1, 0 }, 1, 1, sNow);
    mSchedule.post({ 2, 0 }, 1, 1, sNow);
    mSchedule.post({ 0, 1 }, 1, 0, sNow);
    EXPECT_EQ(mSchedule.countRequired(), 2u);
    const std::optional<TileJob> job = mSchedule.take(sNow);
    ASSERT_TRUE(job.has_value());
    mSchedule.post({ 0, 0 }, 1, 1, sNow);
    EXPECT_EQ(mSchedule.countRequired(), 2u);
    mSchedule.finish(*job, ~SizeMask{ 1 });
    EXPECT_EQ(mSchedule.countRequired(), 1u) << "the mesh has it, so its second build is not waited on";
    moveTo({ 0, 5 });
    EXPECT_EQ(mSchedule.countRequired(), 0u);
}

/// Another worldspace: a job of the one left ends as nothing, and its tile is free at once.
TEST_F(NavTileScheduleTest, aJobFromBeforeAClearEndsAsNothing) {
    mSchedule.post({ 0, 0 }, 1, 1, sNow);
    const std::optional<TileJob> stale = mSchedule.take(sNow);
    ASSERT_TRUE(stale.has_value());
    mSchedule.clear();
    EXPECT_TRUE(mSchedule.isIdle());
    mSchedule.post({ 0, 0 }, 1, 1, sNow);
    const std::optional<TileJob> fresh = mSchedule.take(sNow);
    ASSERT_TRUE(fresh.has_value());
    mSchedule.finish(*stale, ~SizeMask{ 1 });
    EXPECT_FALSE(mSchedule.isIdle()) << "the fresh one is at work";
}

/// What the schedule promises, said with no thought to its cost.
struct Model {
    struct Waiting {
        SizeMask mSizes = 0;
        SizeMask mAbsent = 0;
    };

    struct Working {
        TileJob mJob;
        SizeMask mAbsent = 0;
    };

    TileScheduleSettings mSettings;
    TileArea mArea;
    std::map<TilePosition, Waiting> mWaiting{};
    std::map<TilePosition, TimePoint> mUpdated{};
    std::vector<Working> mWorking{};

    bool isAtWork(const TilePosition& tile) const {
        return std::ranges::any_of(mWorking, [&](const Working& work) { return work.mJob.mTile == tile; });
    }

    bool isRequired(const TilePosition& tile, const SizeMask absent) const {
        const TilePosition apart = tile - mArea.mCentre;
        return absent != 0 && mArea.contains(tile)
            && std::abs(apart.x()) + std::abs(apart.y()) < mSettings.mRequiredDistance;
    }

    std::tuple<bool, std::int64_t> rank(const TilePosition& tile, const SizeMask absent) const {
        return { !isRequired(tile, absent), getSquaredDistance(tile, mArea.mCentre) };
    }

    void setArea(const TileArea& area) {
        mArea = area;
        const auto isOut = [&](const auto& entry) { return !area.contains(entry.first); };
        std::erase_if(mWaiting, isOut);
        std::erase_if(mUpdated, isOut);
    }

    void post(const TilePosition& tile, const SizeMask sizes, const SizeMask absent) {
        Waiting& waiting = mWaiting[tile];
        waiting.mSizes |= sizes;
        waiting.mAbsent |= absent;
    }

    TimePoint getDue(const TilePosition& tile, const Waiting& waiting) const {
        const auto updated = mUpdated.find(tile);
        const TimePoint last = updated == mUpdated.end() ? TimePoint() : updated->second;
        return waiting.mAbsent != 0 ? TimePoint() : last + mSettings.mUpdateInterval;
    }

    /// The rank of the best there is to take, of which there may be several.
    std::optional<std::tuple<bool, std::int64_t>> getBest(const TimePoint now) const {
        std::optional<std::tuple<bool, std::int64_t>> best;
        for (const auto& [tile, waiting] : mWaiting) {
            if (getDue(tile, waiting) <= now && !isAtWork(tile)) {
                const auto candidate = rank(tile, waiting.mAbsent);
                best = best.has_value() ? std::min(*best, candidate) : candidate;
            }
        }
        return best;
    }

    void take(const TileJob& job, const TimePoint now) {
        const auto waiting = mWaiting.find(job.mTile);
        mWorking.push_back({ .mJob = job, .mAbsent = waiting->second.mAbsent });
        if (waiting->second.mAbsent == 0) {
            mUpdated[job.mTile] = now;
        }
        mWaiting.erase(waiting);
    }

    void finish(const std::size_t index, const SizeMask held) {
        if (const auto waiting = mWaiting.find(mWorking[index].mJob.mTile); waiting != mWaiting.end()) {
            waiting->second.mAbsent = waiting->second.mSizes & ~held;
        }
        mWorking.erase(mWorking.begin() + static_cast<std::ptrdiff_t>(index));
    }

    std::size_t countRequired() const {
        std::set<TilePosition> left;
        for (const auto& [tile, waiting] : mWaiting) {
            if (isRequired(tile, waiting.mAbsent)) {
                left.insert(tile);
            }
        }
        for (const Working& work : mWorking) {
            if (isRequired(work.mJob.mTile, work.mAbsent)) {
                left.insert(work.mJob.mTile);
            }
        }
        return left.size();
    }

    std::optional<TimePoint> getNextDue() const {
        std::optional<TimePoint> next;
        for (const auto& [tile, waiting] : mWaiting) {
            if (!isAtWork(tile)) {
                const TimePoint due = getDue(tile, waiting);
                next = next.has_value() ? std::min(*next, due) : due;
            }
        }
        return next;
    }

    void forget(const SizeMask sizes) {
        std::erase_if(mWaiting, [&](auto& entry) {
            entry.second.mSizes &= ~sizes;
            entry.second.mAbsent &= ~sizes;
            return entry.second.mSizes == 0;
        });
        for (Working& work : mWorking) {
            work.mAbsent &= ~sizes;
        }
    }
};

/// **In whatever order it is asked, the schedule is the model**: 40 runs of 2,000 random calls, on an area that walks
/// over nought and is cut by what is loaded.
TEST(NavTileScheduleModelTest, inAnyOrderTheScheduleIsTheModel) {
    const TileScheduleSettings settings{
        .mReach = { .mSquared = 13 }, .mRequiredDistance = 3, .mUpdateInterval = 50ms
    };
    std::size_t taken = 0;
    std::size_t delayed = 0;
    for (std::uint32_t seed = 0; seed < 40; ++seed) {
        SCOPED_TRACE(seed);
        std::mt19937 random(seed);
        const auto roll
            = [&](const std::int32_t most) { return std::uniform_int_distribution<std::int32_t>(0, most)(random); };
        TileSchedule schedule(settings);
        Model model{ .mSettings = settings, .mArea = { .mReach = settings.mReach } };
        const auto setArea = [&](const TilePosition& centre) {
            const TileArea area{ .mCentre = centre, .mReach = settings.mReach, .mLoaded = { { -6, -20 }, { 20, 5 } } };
            schedule.setArea(area);
            model.setArea(area);
        };
        setArea({ 0, 0 });
        TimePoint now = sNow;
        for (std::int32_t step = 0; step < 2000; ++step) {
            now += std::chrono::milliseconds(roll(10));
            const std::int32_t choice = roll(99);
            if (choice < 45) {
                const TilePosition tile = model.mArea.mCentre + TilePosition(roll(6) - 3, roll(6) - 3);
                const auto sizes = static_cast<SizeMask>(roll(14) + 1);
                const SizeMask absent = sizes & static_cast<SizeMask>(roll(1) == 0 ? 0 : roll(15));
                if (model.mArea.contains(tile)) {
                    schedule.post(tile, sizes, absent, sNow);
                    model.post(tile, sizes, absent);
                }
            } else if (choice < 70) {
                const auto best = model.getBest(now);
                const std::optional<TileJob> job = schedule.take(now);
                ASSERT_EQ(job.has_value(), best.has_value());
                if (job.has_value()) {
                    const auto waiting = model.mWaiting.find(job->mTile);
                    ASSERT_NE(waiting, model.mWaiting.end());
                    ASSERT_FALSE(model.isAtWork(job->mTile));
                    ASSERT_LE(model.getDue(job->mTile, waiting->second), now);
                    ASSERT_EQ(job->mSizes, waiting->second.mSizes);
                    ASSERT_EQ(model.rank(job->mTile, waiting->second.mAbsent), *best);
                    model.take(*job, now);
                    ++taken;
                }
            } else if (choice < 90) {
                if (!model.mWorking.empty()) {
                    const auto index
                        = static_cast<std::size_t>(roll(static_cast<std::int32_t>(model.mWorking.size()) - 1));
                    const auto held = static_cast<SizeMask>(roll(15));
                    schedule.finish(model.mWorking[index].mJob, ~held);
                    model.finish(index, held);
                }
            } else if (choice < 95) {
                setArea(model.mArea.mCentre + TilePosition(roll(2) - 1, roll(2) - 1));
            } else if (choice < 97) {
                const auto sizes = static_cast<SizeMask>(1 << roll(3));
                schedule.forget(sizes);
                model.forget(sizes);
            } else if (choice < 99) {
                ASSERT_EQ(schedule.countRequired(), model.countRequired());
            } else {
                schedule.clear();
                model.mWaiting.clear();
                model.mUpdated.clear();
                model.mWorking.clear();
            }

            ASSERT_EQ(schedule.getNextDue(), model.getNextDue()) << step;
            const TileScheduleStats stats = schedule.getStats(now);
            ASSERT_EQ(stats.mWaiting, model.mWaiting.size()) << step;
            ASSERT_EQ(stats.mAtWork, model.mWorking.size()) << step;
            ASSERT_EQ(schedule.isIdle(), model.mWaiting.empty() && model.mWorking.empty());
            delayed += stats.mDelayed;
        }
    }
    EXPECT_GT(taken, 5000u);
    EXPECT_GT(delayed, 1000u) << "the interval was met";
}

/// **A tile lies waiting since it was asked for, and not before it was due**: posted at 10 ms and again at 20, it has
/// waited since 10; built at 30 and posted at 35, its interval of 50 ms holds it back until 80.
TEST_F(NavTileScheduleTest, aTileWaitsSinceItWasAskedForAndDue) {
    mSchedule.post({ 0, 0 }, 1, 0, sNow + 10ms);
    mSchedule.post({ 0, 0 }, 2, 0, sNow + 20ms);
    const std::optional<TileJob> first = mSchedule.take(sNow + 30ms);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->mAsked, sNow + 10ms);
    mSchedule.finish(*first, 0);

    mSchedule.post({ 0, 0 }, 1, 0, sNow + 35ms);
    const std::optional<TileJob> again = mSchedule.take(sNow + 90ms);
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(again->mAsked, sNow + 80ms);
}
} // namespace
} // namespace Nav
