#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/platform/sharedmemory.hpp>
#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>
#include <components/vitals/limit.hpp>

namespace Vitals {
namespace {
using std::chrono::milliseconds;
using std::chrono::seconds;
using TimePoint = std::chrono::steady_clock::time_point;

constexpr Flag sLow{ .mName = "low", .mWeight = Weight::Sign };
constexpr Flag sBusy{ .mName = "busy", .mWeight = Weight::Cost };

const Moment& newest(const History& history) {
    return history.mMoments[(history.mKept - 1) % sMomentsKept];
}

std::size_t figureNamed(const Block& block, const std::string& name) {
    return static_cast<std::size_t>(std::ranges::find_if(block.mFigures, [&](const FigureRow& row) {
        return name == row.mName;
    }) - block.mFigures.begin());
}

struct VitalsBoardTest : testing::Test {
    std::unique_ptr<Board> mBoard = std::make_unique<Board>(std::span<std::byte>());
    std::unique_ptr<Block> mCopy = std::make_unique<Block>();
    TimePoint mStart = std::chrono::steady_clock::now();
    std::vector<Incident> mRaised;

    void sampleAt(const std::chrono::nanoseconds since) { mBoard->sample(mStart + since); }

    /// How many times `flag` was raised since this was last asked.
    std::uint64_t timesOf(const Flag& flag) {
        mBoard->takeRaised(mRaised);
        std::uint64_t times = 0;
        for (const Incident& incident : mRaised) {
            times += incident.mFlag == &flag ? incident.mTimes : 0;
        }
        return times;
    }
};

/// **What a board keeps in a room is read from another mapping of it**, as the crash monitor reads a game that is gone.
TEST_F(VitalsBoardTest, aBoardInARoomIsReadFromASecondMappingOfIt) {
    const std::string name = "openmw-vitals-test";
    const Platform::SharedMemory made = Platform::SharedMemory::create(name, sizeof(Block));
    ASSERT_NE(made.data(), nullptr);
    Board board(std::span(static_cast<std::byte*>(made.data()), sizeof(Block)));
    const Figure held = board.addFigure("held", Unit::Bytes, Kind::Level);
    held.set(1234.0);
    board.sample(mStart);
    board.raise(sBusy, { .mSubject = "models", .mNote = "2 ms", .mWorst = 2.0 });

    const Platform::SharedMemory opened = Platform::SharedMemory::open(name, sizeof(Block));
    ASSERT_NE(opened.data(), nullptr);
    ASSERT_NE(opened.data(), made.data());
    copyBlock(*static_cast<const Block*>(opened.data()), *mCopy);

    const std::size_t at = figureNamed(*mCopy, "held");
    ASSERT_LT(at, mCopy->mFigureCount);
    EXPECT_EQ(mCopy->mFigures[at].mValue, 1234.0);
    ASSERT_EQ(mCopy->mSeconds.mKept, 1u);
    EXPECT_EQ(mCopy->mSeconds.mMoments[0].mValues[at], 1234.0f);
    ASSERT_EQ(mCopy->mIncidentCount, 1u);
    EXPECT_STREQ(mCopy->mFlags[mCopy->mIncidents[0].mFlag].mName, "busy");
    EXPECT_STREQ(mCopy->mIncidents[0].mSubject, "models");
    EXPECT_STREQ(mCopy->mIncidents[0].mNote, "2 ms");
}

/// A row its writer stopped in reads as one, and a count no board wrote is held to the room.
TEST_F(VitalsBoardTest, aRowHalfWrittenIsSeenToBe) {
    mBoard->raise(sBusy, { .mSubject = "models" });
    sampleAt(seconds(0));
    mBoard->copy(*mCopy);
    EXPECT_EQ(mCopy->mIncidents[0].mSequence % 2, 0u);
    EXPECT_EQ(mCopy->mSeconds.mMoments[0].mSequence % 2, 0u);

    ++mCopy->mIncidents[0].mSequence;
    mCopy->mFigureCount = 70000;
    const std::unique_ptr<Block> again = std::make_unique<Block>();
    copyBlock(*mCopy, *again);
    EXPECT_EQ(again->mIncidents[0].mSequence % 2, 1u);
    EXPECT_EQ(again->mFigureCount, sFiguresMost);
}

/// A figure nobody has set yet says nothing, and no limit judges it.
TEST_F(VitalsBoardTest, aFigureNotSetIsNoNumberAndPastNoLimit) {
    const Figure left = mBoard->addFigure("left", Unit::Bytes, Kind::Level);
    mBoard->addLimit(
        { .mFigure = left, .mSide = Limit::Side::Under, .mBound = 10.0, .mFor = seconds(0), .mFlag = &sLow }
    );
    sampleAt(seconds(0));
    mBoard->copy(*mCopy);
    EXPECT_TRUE(std::isnan(newest(mCopy->mSeconds).mValues[figureNamed(*mCopy, "left")]));
    EXPECT_EQ(timesOf(sLow), 0u);

    left.set(9.0);
    sampleAt(seconds(1));
    EXPECT_EQ(timesOf(sLow), 1u);
}

/// **A limit raises past its bound and not at it, for its time and not a second less**, and again only after the figure
/// came back.
TEST_F(VitalsBoardTest, aLimitRaisesPastItsBoundForItsTime) {
    for (const Limit::Side side : { Limit::Side::Over, Limit::Side::Under }) {
        mBoard = std::make_unique<Board>(std::span<std::byte>());
        const Figure figure = mBoard->addFigure("figure", Unit::Number, Kind::Level);
        mBoard->addLimit({ .mFigure = figure, .mSide = side, .mBound = 100.0, .mFor = seconds(5), .mFlag = &sLow });
        const double past = side == Limit::Side::Over ? 101.0 : 99.0;
        const double worse = side == Limit::Side::Over ? 130.0 : 70.0;

        figure.set(100.0);
        for (std::int32_t at = 0; at <= 10; ++at) {
            sampleAt(seconds(at));
        }
        EXPECT_EQ(timesOf(sLow), 0u) << "at the bound";

        // Past it from 11 on, so for five seconds at 16.
        figure.set(past);
        for (std::int32_t at = 11; at <= 15; ++at) {
            sampleAt(seconds(at));
        }
        EXPECT_EQ(timesOf(sLow), 0u) << "a second less";
        sampleAt(seconds(16));
        ASSERT_EQ(timesOf(sLow), 1u);
        EXPECT_EQ(mRaised[0].mSubject, "figure");
        EXPECT_EQ(mRaised[0].mWorst, 1.0) << "how far past";
        EXPECT_EQ(mRaised[0].mLast, mStart + seconds(16));

        // It goes on, and the row keeps the worst of it while nothing is raised anew.
        figure.set(worse);
        sampleAt(seconds(17));
        EXPECT_EQ(timesOf(sLow), 0u) << "raised twice for one stretch";
        ASSERT_EQ(mRaised.size(), 1u) << "what got worse is told";
        EXPECT_EQ(mRaised[0].mNote, side == Limit::Side::Over ? "130" : "70");
        figure.set(past);
        sampleAt(seconds(18));
        EXPECT_EQ(timesOf(sLow), 0u);
        EXPECT_TRUE(mRaised.empty()) << "and what did not is not";
        mBoard->copy(*mCopy);
        EXPECT_EQ(mCopy->mIncidents[0].mTimes, 1u);
        EXPECT_EQ(mCopy->mIncidents[0].mWorst, 30.0);
        EXPECT_EQ(
            mCopy->mIncidents[0].mLast, std::chrono::nanoseconds((mStart + seconds(18)).time_since_epoch()).count()
        );

        figure.set(100.0);
        sampleAt(seconds(19));
        figure.set(past);
        for (std::int32_t at = 20; at <= 25; ++at) {
            sampleAt(seconds(at));
        }
        EXPECT_EQ(timesOf(sLow), 1u) << "come back and gone past again";
    }
}

/// 30 more in half a second is 60 a second, in the history and for the limit; the same 30 in a second is not.
TEST_F(VitalsBoardTest, aTotalIsKeptAndJudgedByItsRate) {
    const Figure total = mBoard->addFigure("loaded", Unit::Number, Kind::Total);
    mBoard->addLimit(
        { .mFigure = total, .mSide = Limit::Side::Over, .mBound = 50.0, .mFor = seconds(0), .mFlag = &sBusy }
    );
    const auto rate = [&] {
        mBoard->copy(*mCopy);
        return newest(mCopy->mSeconds).mValues[figureNamed(*mCopy, "loaded")];
    };

    total.set(1000.0);
    sampleAt(seconds(0));
    EXPECT_EQ(rate(), 0.0f) << "nothing before the first sample to tell a rate by";

    total.set(1030.0);
    sampleAt(seconds(1));
    EXPECT_EQ(rate(), 30.0f);
    EXPECT_EQ(timesOf(sBusy), 0u);

    total.set(1060.0);
    sampleAt(milliseconds(1500));
    EXPECT_EQ(rate(), 60.0f);
    EXPECT_EQ(timesOf(sBusy), 1u);
}

/// A machine that slept, or a debugger, is no incident: the limit's time starts again behind the gap.
TEST_F(VitalsBoardTest, aGapInTheSamplesJudgesNothing) {
    const Figure figure = mBoard->addFigure("figure", Unit::Number, Kind::Level);
    mBoard->addLimit(
        { .mFigure = figure, .mSide = Limit::Side::Over, .mBound = 0.0, .mFor = seconds(3), .mFlag = &sLow }
    );
    figure.set(1.0);
    sampleAt(seconds(0));
    sampleAt(seconds(2));

    // Exactly the longest gap is a slow second still.
    sampleAt(seconds(2) + Board::sGapMost);
    EXPECT_EQ(timesOf(sLow), 1u);

    figure.set(0.0);
    sampleAt(seconds(8));
    figure.set(1.0);
    sampleAt(seconds(9));
    const seconds slept = seconds(9) + Board::sGapMost + seconds(1);
    sampleAt(slept);
    sampleAt(slept + seconds(1));
    sampleAt(slept + seconds(3));
    EXPECT_EQ(timesOf(sLow), 0u);
    sampleAt(slept + seconds(4));
    EXPECT_EQ(timesOf(sLow), 1u);
}

/// Incidents are one a flag and subject, with the note of the worst, and each is taken once.
TEST_F(VitalsBoardTest, whatIsRaisedIsCountedBySubjectAndTakenOnce) {
    mBoard->raise(sBusy, { .mSubject = "models", .mNote = "first", .mWorst = 3.0 });
    mBoard->raise(sBusy, { .mSubject = "images", .mNote = "other", .mWorst = 1.0 });
    mBoard->raise(sBusy, { .mSubject = "models", .mNote = "worst", .mWorst = 5.0 });
    mBoard->raise(sBusy, { .mSubject = "models", .mNote = "last", .mWorst = 4.0 });
    mBoard->raise(sLow, { .mSubject = "models" });

    mBoard->takeRaised(mRaised);
    ASSERT_EQ(mRaised.size(), 3u);
    EXPECT_EQ(mRaised[0].mFlag, &sBusy);
    EXPECT_EQ(mRaised[0].mSubject, "models");
    EXPECT_EQ(mRaised[0].mNote, "worst");
    EXPECT_EQ(mRaised[0].mTimes, 3u);
    EXPECT_EQ(mRaised[0].mWorst, 5.0);
    EXPECT_LE(mRaised[0].mFirst, mRaised[0].mLast);
    EXPECT_EQ(mRaised[1].mSubject, "images");
    EXPECT_EQ(mRaised[2].mFlag, &sLow);

    mBoard->takeRaised(mRaised);
    EXPECT_TRUE(mRaised.empty());

    // What is taken next says what came since, and the block what came in all.
    mBoard->raise(sBusy, { .mSubject = "models", .mNote = "again", .mWorst = 2.0 });
    mBoard->takeRaised(mRaised);
    ASSERT_EQ(mRaised.size(), 1u);
    EXPECT_EQ(mRaised[0].mTimes, 1u);
    EXPECT_EQ(mRaised[0].mNote, "again");
    mBoard->copy(*mCopy);
    EXPECT_EQ(mCopy->mIncidents[0].mTimes, 4u);
    EXPECT_STREQ(mCopy->mIncidents[0].mNote, "worst");
}

/// **At the bound the row met longest ago gives way**, its flag keeps the count, and the board says that it was full.
TEST_F(VitalsBoardTest, theIncidentPastTheLastTakesTheRowMetLongestAgo) {
    for (std::size_t at = 0; at < sIncidentsMost; ++at) {
        mBoard->raise(sBusy, { .mSubject = std::format("subject {}", at) });
    }
    mBoard->raise(sBusy, { .mSubject = "subject 0" });
    sampleAt(seconds(1));
    EXPECT_EQ(timesOf(sBusy), sIncidentsMost + 1);
    EXPECT_EQ(timesOf(sVitalsFull), 0u);

    mBoard->raise(sBusy, { .mSubject = "one more" });
    mBoard->copy(*mCopy);
    EXPECT_EQ(mCopy->mIncidentCount, sIncidentsMost);
    const auto stands = [&](const std::string& subject) {
        return std::ranges::any_of(mCopy->mIncidents, [&](const IncidentRow& row) { return subject == row.mSubject; });
    };
    EXPECT_TRUE(stands("one more"));
    EXPECT_TRUE(stands("subject 0"));
    EXPECT_FALSE(stands("subject 1"));
    EXPECT_TRUE(stands("subject 2"));
    EXPECT_EQ(mCopy->mFlags[0].mTimes, sIncidentsMost + 2);

    sampleAt(seconds(2));
    EXPECT_EQ(timesOf(sVitalsFull), 1u);
}

/// The 257th figure writes nowhere, and no limit judges it.
TEST_F(VitalsBoardTest, aFigurePastTheLastGoesNowhere) {
    Board& board = *mBoard;
    board.copy(*mCopy);
    std::vector<Figure> added;
    // A name is a literal, so the board's rows are filled by a template over the numbers.
    const auto fill = [&]<std::size_t... at>(std::index_sequence<at...>) {
        static constexpr auto names = [] {
            std::array<std::array<char, 8>, sizeof...(at)> made{};
            for (std::size_t each = 0; each < made.size(); ++each) {
                made[each] = { 'f', static_cast<char>('0' + each / 100), static_cast<char>('0' + each / 10 % 10),
                    static_cast<char>('0' + each % 10) };
            }
            return made;
        }();
        (added.push_back(board.addFigure(Common::Label(names[at].data()), Unit::Number, Kind::Level)), ...);
    };
    fill(std::make_index_sequence<sFiguresMost>{});
    board.copy(*mCopy);
    EXPECT_EQ(mCopy->mFigureCount, sFiguresMost);

    added.back().set(5.0);
    board.addLimit(
        { .mFigure = added.back(), .mSide = Limit::Side::Over, .mBound = 0.0, .mFor = seconds(0), .mFlag = &sLow }
    );
    sampleAt(seconds(0));
    EXPECT_EQ(timesOf(sLow), 0u);
}

/// A minute's row is the mean of its sixty samples, and both histories keep the newest 120.
TEST_F(VitalsBoardTest, theHistoryKeepsSecondsAndTheMeansOfMinutes) {
    const Figure figure = mBoard->addFigure("figure", Unit::Number, Kind::Level);
    for (std::int32_t at = 0; at < 60; ++at) {
        figure.set(at);
        sampleAt(seconds(at));
    }
    mBoard->copy(*mCopy);
    const std::size_t row = figureNamed(*mCopy, "figure");
    ASSERT_EQ(mCopy->mMinutes.mKept, 1u);
    EXPECT_EQ(mCopy->mMinutes.mMoments[0].mValues[row], 29.5f) << "the mean of 0 to 59";

    for (std::int32_t at = 60; at < 121; ++at) {
        figure.set(at);
        sampleAt(seconds(at));
    }
    mBoard->copy(*mCopy);
    EXPECT_EQ(mCopy->mSeconds.mKept, 121u);
    EXPECT_EQ(mCopy->mSeconds.mMoments[0].mValues[row], 120.0f) << "the newest over the oldest";
    EXPECT_EQ(mCopy->mSeconds.mMoments[1].mValues[row], 1.0f);
    EXPECT_EQ(mCopy->mMinutes.mKept, 2u);
}

/// Parts store and raise on threads of their own while another samples, copies and takes: nothing is lost.
TEST_F(VitalsBoardTest, everyThreadsRaisesAreCountedWhileTheBoardIsRead) {
    constexpr std::uint64_t each = 2000;
    const std::array<Figure, 2> figures{
        mBoard->addFigure("first", Unit::Number, Kind::Level),
        mBoard->addFigure("second", Unit::Number, Kind::Level),
    };
    std::uint64_t taken = 0;
    {
        std::vector<std::jthread> writers;
        writers.reserve(figures.size());
        for (const Figure& figure : figures) {
            writers.emplace_back([&board = *mBoard, figure] {
                for (std::uint64_t at = 1; at <= each; ++at) {
                    figure.set(static_cast<double>(at));
                    board.raise(sBusy, { .mSubject = "shared", .mWorst = static_cast<double>(at) });
                }
            });
        }
        for (std::int32_t at = 0; at < 50; ++at) {
            sampleAt(seconds(at));
            mBoard->copy(*mCopy);
            taken += timesOf(sBusy);
        }
    }
    taken += timesOf(sBusy);
    EXPECT_EQ(taken, 2 * each);

    sampleAt(seconds(50));
    mBoard->copy(*mCopy);
    EXPECT_EQ(mCopy->mIncidents[0].mTimes, 2 * each);
    EXPECT_EQ(mCopy->mIncidents[0].mWorst, static_cast<double>(each));
    EXPECT_EQ(newest(mCopy->mSeconds).mValues[figureNamed(*mCopy, "second")], static_cast<float>(each));
}

/// A subject longer than its room is cut at a character, and is one subject with another of the same start.
TEST_F(VitalsBoardTest, aSubjectIsCutToItsRoom) {
    const std::string start(sSubjectRoom - 2, 'a');
    mBoard->raise(sBusy, { .mSubject = start + "\xC3\xA9 one" });
    mBoard->raise(sBusy, { .mSubject = start + "\xC3\xA9 two" });
    mBoard->takeRaised(mRaised);
    ASSERT_EQ(mRaised.size(), 1u);
    EXPECT_EQ(mRaised[0].mSubject, start);
    EXPECT_EQ(mRaised[0].mTimes, 2u);
}
} // namespace
} // namespace Vitals
