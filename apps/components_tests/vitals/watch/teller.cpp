#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>
#include <components/vitals/limit.hpp>
#include <components/vitals/watch/teller.hpp>

namespace Vitals {
namespace {
using std::chrono::minutes;
using std::chrono::seconds;
using Lines = std::vector<std::string>;

constexpr Flag sBroken{ .mName = "broken", .mWeight = Weight::Fault };
constexpr Flag sSlow{ .mName = "slow", .mWeight = Weight::Cost, .mSaid = Said::TenSeconds };
constexpr Flag sOut{ .mName = "memory-out", .mWeight = Weight::Cost };
constexpr Flag sLow{ .mName = "memory-low", .mWeight = Weight::Sign };
constexpr Flag sLogged{ .mName = "refused", .mWeight = Weight::Fault, .mSaid = Said::Already };

struct VitalsTellerTest : testing::Test {
    Board mBoard{ std::span<std::byte>() };
    Teller mTeller{ mBoard, Speaks::InTheLog };
    std::vector<Telling> mTold;

    /// A raise is stamped with the clock's own now, so the seconds told are counted from it.
    std::chrono::steady_clock::time_point mStart = std::chrono::steady_clock::now();

    Lines tellAt(const seconds since) {
        mTold.clear();
        mTeller.tell(mStart + since, mTold);
        return texts();
    }

    Lines finish() {
        mTold.clear();
        mTeller.finish(mTold);
        return texts();
    }

    Lines texts() const {
        Lines lines;
        std::ranges::transform(mTold, std::back_inserter(lines), &Telling::mText);
        return lines;
    }
};

/// A fault is told the first time for each subject, and counted after.
TEST_F(VitalsTellerTest, aFaultIsToldOnceForEachSubject) {
    mBoard.raise(sBroken, { .mSubject = "a.nif", .mNote = "no root" });
    EXPECT_EQ(tellAt(seconds(0)), (Lines{ "broken \"a.nif\": no root" }));
    EXPECT_EQ(mTold[0].mWeight, Weight::Fault);

    mBoard.raise(sBroken, { .mSubject = "a.nif", .mNote = "no root" });
    mBoard.raise(sBroken, { .mSubject = "b.nif" });
    EXPECT_EQ(tellAt(seconds(1)), (Lines{ "broken \"b.nif\"" }));
    EXPECT_EQ(tellAt(seconds(2)), Lines{});

    EXPECT_EQ(finish(), (Lines{ "Over the session: broken, 3 times, last \"b.nif\"" }));
}

/// **A sign is told beside a cost and never alone**, not even at the end.
TEST_F(VitalsTellerTest, aSignIsToldBesideACostAlone) {
    mBoard.raise(sLow, { .mSubject = "memory available", .mNote = "310 MiB" });
    EXPECT_EQ(tellAt(seconds(0)), Lines{});
    EXPECT_EQ(finish(), Lines{});

    mBoard.raise(sSlow, { .mSubject = "frame", .mNote = "240 ms", .mWorst = 240.0 });
    EXPECT_EQ(
        tellAt(seconds(1)),
        (Lines{ "slow \"frame\": 240 ms\n    Just before: memory-low \"memory available\" (310 MiB)" })
    );
    EXPECT_EQ(
        finish(), (Lines{ "Over the session: slow \"frame\" (240 ms); memory-low \"memory available\" (310 MiB)" })
    );
}

/// What a limit keeps judging is beside a cost for as long as it lasts, and ten seconds after, and no longer.
TEST_F(VitalsTellerTest, aSignStandsBesideACostForTenSecondsAfterItsEnd) {
    const Figure memory = mBoard.addFigure("memory available", Unit::Number, Kind::Level);
    mBoard.addLimit(
        { .mFigure = memory, .mSide = Limit::Side::Under, .mBound = 100.0, .mFor = seconds(0), .mFlag = &sLow }
    );
    // The samples lie behind the raises, which are stamped with the clock's now.
    memory.set(90.0);
    mBoard.sample(mStart - seconds(12));
    mBoard.sample(mStart - seconds(9));
    memory.set(200.0);
    mBoard.sample(mStart - seconds(8));
    mBoard.raise(sBroken, { .mSubject = "near" });
    EXPECT_EQ(tellAt(seconds(0)), (Lines{ "broken \"near\"\n    Just before: memory-low \"memory available\" (90)" }));

    Board other{ std::span<std::byte>() };
    const Figure again = other.addFigure("memory available", Unit::Number, Kind::Level);
    other.addLimit(
        { .mFigure = again, .mSide = Limit::Side::Under, .mBound = 100.0, .mFor = seconds(0), .mFlag = &sLow }
    );
    again.set(90.0);
    other.sample(mStart - seconds(11));
    other.raise(sBroken, { .mSubject = "far" });
    Teller teller(other, Speaks::InTheLog);
    mTold.clear();
    teller.tell(mStart, mTold);
    EXPECT_EQ(texts(), (Lines{ "broken \"far\"" }));
}

/// The first slow frame is told at once, and of those within ten seconds of it the worst, as the ten seconds end.
TEST_F(VitalsTellerTest, ofTenSecondsTheWorstIsTold) {
    const auto slow = [&](const double took) {
        mBoard.raise(sSlow, { .mSubject = "frame", .mNote = std::format("{} ms", took), .mWorst = took });
    };
    slow(120.0);
    EXPECT_EQ(tellAt(seconds(0)), (Lines{ "slow \"frame\": 120 ms" }));
    slow(150.0);
    EXPECT_EQ(tellAt(seconds(1)), Lines{});
    slow(300.0);
    EXPECT_EQ(tellAt(seconds(2)), Lines{});
    slow(200.0);
    EXPECT_EQ(tellAt(seconds(9)), Lines{});
    EXPECT_EQ(tellAt(seconds(10)), (Lines{ "The worst of 3 times: slow \"frame\": 300 ms" }));

    // The line stands for ten seconds of its own, and a quiet stretch ends it.
    slow(130.0);
    EXPECT_EQ(tellAt(seconds(19)), Lines{});
    EXPECT_EQ(tellAt(seconds(20)), (Lines{ "slow \"frame\": 130 ms" }));
    EXPECT_EQ(tellAt(seconds(30)), Lines{});
    slow(140.0);
    EXPECT_EQ(tellAt(seconds(31)), (Lines{ "slow \"frame\": 140 ms" }));

    // What waits is told at the end.
    slow(160.0);
    EXPECT_EQ(tellAt(seconds(32)), Lines{});
    const Lines last = finish();
    ASSERT_EQ(last.size(), 2u);
    EXPECT_EQ(last[0], "slow \"frame\": 160 ms");
    EXPECT_EQ(last[1], "Over the session: slow, 7 times, last \"frame\" (300 ms)");
}

/// **Nearly no memory is told at the sample that finds it**, as the system may end the game and its monitor together.
TEST_F(VitalsTellerTest, memoryRunOutIsToldAtOnce) {
    const Figure memory = mBoard.addFigure("memory available", Unit::Bytes, Kind::Level);
    mBoard.addLimit(
        {
            .mFigure = memory,
            .mSide = Limit::Side::Under,
            .mBound = 256.0 * 1024.0 * 1024.0,
            .mFor = seconds(2),
            .mFlag = &sOut,
        }
    );
    memory.set(200.0 * 1024.0 * 1024.0);
    mBoard.sample(mStart);
    EXPECT_EQ(tellAt(seconds(0)), Lines{});
    mBoard.sample(mStart + seconds(2));
    EXPECT_EQ(tellAt(seconds(2)), (Lines{ "memory-out \"memory available\": 200 MiB" }));
}

/// What its owner logged is counted and not told.
TEST_F(VitalsTellerTest, whatWasSaidAlreadyIsNotToldAgain) {
    mBoard.raise(sLogged, { .mSubject = "a.nif" });
    EXPECT_EQ(tellAt(seconds(0)), Lines{});
    EXPECT_EQ(finish(), (Lines{ "Over the session: refused \"a.nif\"" }));
}

/// Past the bound a new subject is counted and not told.
TEST_F(VitalsTellerTest, noMoreSubjectsAreToldThanTheBound) {
    for (std::size_t at = 0; at < Teller::sToldMost; ++at) {
        mBoard.raise(sBroken, { .mSubject = std::format("{}", at) });
    }
    EXPECT_EQ(tellAt(seconds(0)).size(), Teller::sToldMost);
    mBoard.raise(sBroken, { .mSubject = "one more" });
    EXPECT_EQ(tellAt(seconds(1)), Lines{});
}

/// What is held at the end is set against ten minutes in: 110 from 100 is no growth, and 120 from 100 is.
TEST_F(VitalsTellerTest, whatGrewSinceTenMinutesInIsToldAtTheEnd) {
    const Figure grew = mBoard.addFigure("grew", Unit::Number, Kind::Level);
    const Figure stood = mBoard.addFigure("stood", Unit::Number, Kind::Level);
    const Figure took = mBoard.addFigure("took", Unit::Milliseconds, Kind::Level);
    const auto at = [&](const seconds since, const double grown, const double steady) {
        grew.set(grown);
        stood.set(steady);
        took.set(grown);
        mBoard.sample(mStart + since);
        EXPECT_EQ(tellAt(since), Lines{});
    };
    at(seconds(0), 10.0, 10.0);
    at(minutes(10), 100.0, 100.0);
    at(minutes(11), 105.0, 100.0);
    at(minutes(20), 120.0, 110.0);
    EXPECT_EQ(finish(), (Lines{ "Grown since ten minutes in: grew 100 to 120" }));
}
} // namespace
} // namespace Vitals
