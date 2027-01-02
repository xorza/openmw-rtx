#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <components/debug/debuglog.hpp>
#include <components/startup/logcounter.hpp>
#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>
#include <components/vitals/telling.hpp>

namespace {
using Startup::LogCounter;

struct StartupLogCounterTest : testing::Test {
    Vitals::Board mBoard{ std::span<std::byte>() };
    LogCounter mCounter{ mBoard };
    std::vector<Vitals::Incident> mRaised;

    /// What `flag` was raised about since this was last asked, a subject with how often it was.
    std::vector<std::string> raisedOf(const Vitals::Flag& flag) {
        mBoard.takeRaised(mRaised);
        std::vector<std::string> subjects;
        for (const Vitals::Incident& incident : mRaised) {
            if (incident.mFlag == &flag) {
                subjects.push_back(std::to_string(incident.mTimes) + " " + incident.mSubject);
            }
        }
        return subjects;
    }

    float newest(const std::string& name) {
        const std::unique_ptr<Vitals::Block> block = std::make_unique<Vitals::Block>();
        mBoard.copy(*block);
        const auto row = std::ranges::find(block->mFigures, name, &Vitals::FigureRow::mName);
        return Vitals::newestOf(block->mSeconds).mValues[row - block->mFigures.begin()];
    }
};

/// Errors and warnings are raised by their text, and what is neither is only counted.
TEST_F(StartupLogCounterTest, anErrorAndAWarningAreRaisedByTheirText) {
    mCounter.count(Debug::Error, "no root\r\n");
    mCounter.count(Debug::Error, "no root\n");
    mCounter.count(Debug::Info, "loaded\n");
    EXPECT_EQ(raisedOf(Startup::sLogError), (std::vector<std::string>{ "2 no root" }));
    mCounter.count(Debug::Warning, "slow\n");
    mCounter.count(Debug::Error, "no leaf\n");
    EXPECT_EQ(raisedOf(Startup::sLogWarning), (std::vector<std::string>{ "1 slow" }));

    // What the board tells through the log is none of it.
    {
        const Vitals::TellingScope telling;
        mCounter.count(Debug::Warning, "log-error \"no root\"\n");
    }
    EXPECT_TRUE(raisedOf(Startup::sLogWarning).empty());

    const auto now = std::chrono::steady_clock::now();
    mBoard.sample(now);
    for (std::int32_t at = 0; at < 10; ++at) {
        mCounter.count(Debug::Info, "loaded\n");
    }
    mBoard.sample(now + std::chrono::seconds(2));
    EXPECT_EQ(newest("log lines"), 5.0f) << "10 lines in 2 seconds";
    EXPECT_EQ(newest("distinct log errors"), 2.0f);
}

/// A line is a repeated one at its hundredth time, whatever its level, and once.
TEST_F(StartupLogCounterTest, aLineIsRaisedAtItsHundredthTime) {
    const auto say = [&](const std::uint32_t times) {
        for (std::uint32_t at = 0; at < times; ++at) {
            mCounter.count(Debug::Verbose, "again\n");
        }
    };
    say(LogCounter::sRepeatsMost - 1);
    EXPECT_TRUE(raisedOf(Startup::sLogRepeats).empty());
    say(1);
    EXPECT_EQ(raisedOf(Startup::sLogRepeats), (std::vector<std::string>{ "1 again" }));
    say(2 * LogCounter::sRepeatsMost);
    EXPECT_TRUE(raisedOf(Startup::sLogRepeats).empty());
}

/// 600 lines a second for five seconds are a flood, and for four they are not.
TEST_F(StartupLogCounterTest, aFloodIsManyLinesForFiveSeconds) {
    const auto start = std::chrono::steady_clock::now();
    mBoard.sample(start);
    for (std::int32_t second = 1; second <= 6; ++second) {
        for (std::int32_t at = 0; at < 600; ++at) {
            mCounter.count(Debug::Info, std::to_string(second * 1000 + at));
        }
        mBoard.sample(start + std::chrono::seconds(second));
        EXPECT_EQ(raisedOf(Startup::sLogFlood).size(), second == 6 ? 1u : 0u) << second;
    }
}
} // namespace
