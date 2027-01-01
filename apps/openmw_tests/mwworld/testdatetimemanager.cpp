#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <sstream>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/globals.hpp>
#include <apps/openmw/mwworld/timestamp.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/loadglob.hpp>

namespace MWWorld {
namespace {
/// **The watch holds each frame's game time against the last frame's**, whoever wrote it: the first frame after a reset
/// has nothing to hold against; a frame that advanced the clock its step, and one that held it, are no jump; a frame
/// after `set gamehour to 21`, or after a Lua script wrote it while the last frame drew, is. A frame of a sixtieth of a
/// second at the game's thirty to one is 1/7200 of an hour. **A write within a quarter of an hour of the frame's step
/// is none** (`HourWatch::sStepPastHours`): a minute passed as a container closes, and a quarter of an hour; a
/// sixteenth of an hour more is one.
TEST(MWWorldClockJumpTest, theWatchHoldsEachFramesTimeAgainstTheLastFrames) {
    constexpr double step = 1.0 / 7200.0;
    HourWatch watch;
    EXPECT_FALSE(watch.jumped(36.0, step)) << "nothing seen yet";
    EXPECT_FALSE(watch.jumped(36.0 + step, step)) << "one frame's step";
    EXPECT_FALSE(watch.jumped(36.0 + step, step)) << "a held hour";
    EXPECT_FALSE(watch.jumped(36.0, step)) << "a step back";
    EXPECT_TRUE(watch.jumped(45.0, step)) << "set gamehour to 21";
    EXPECT_FALSE(watch.jumped(45.0 + step, step)) << "and on from there";
    EXPECT_FALSE(watch.jumped(45.0 + 1.0 / 60.0, step)) << "a minute a script passed";
    EXPECT_FALSE(watch.jumped(45.25, step)) << "a quarter of an hour less the minute";
    EXPECT_FALSE(watch.jumped(45.5, step)) << "a quarter of an hour";
    EXPECT_FALSE(watch.jumped(45.25, step)) << "and the same back";
    EXPECT_TRUE(watch.jumped(45.5625, step)) << "a quarter and a sixteenth";
    EXPECT_TRUE(watch.jumped(45.25, step)) << "and the same back";
    EXPECT_FALSE(watch.jumped(47.25, 2.0)) << "a fast clock's step of two hours";
    watch.reset();
    EXPECT_FALSE(watch.jumped(3.0, step)) << "a load, which is a cut of its own";
}

/// Midnight is an hour like any other, and a whole day is a jump though the hour of the day is the same: the moons'
/// light is another. A script that writes 23.9 over an hour past midnight moves the clock a day on, less the step.
TEST(MWWorldClockJumpTest, theWatchCountsDaysAndNotOnlyTheHour) {
    constexpr double step = 1.0 / 7200.0;
    HourWatch watch;
    EXPECT_FALSE(watch.jumped(48.0 - step / 2.0, step));
    EXPECT_FALSE(watch.jumped(48.0 + step / 2.0, step)) << "a step over midnight";
    EXPECT_TRUE(watch.jumped(72.0 - step / 2.0, step)) << "the hour before midnight, held past it";
    EXPECT_TRUE(watch.jumped(96.0 - step / 2.0, step)) << "a day on";
    EXPECT_TRUE(watch.jumped(72.0 - step / 2.0, step)) << "and a day back";
}

TEST(MWWorldToTimeStampTest, shouldSplitHoursIntoDaysAndHour) {
    const TimeStamp time = toTimeStamp(24 + 11.5);
    EXPECT_FLOAT_EQ(time.getHour(), 11.5f);
    EXPECT_EQ(time.getDay(), 1);
}

TEST(MWWorldToTimeStampTest, shouldMoveDaysAtMidnight) {
    const TimeStamp time = toTimeStamp(24 + 23.5 + 1);
    EXPECT_FLOAT_EQ(time.getHour(), 0.5f);
    EXPECT_EQ(time.getDay(), 2);
}

TEST(MWWorldToTimeStampTest, shouldKeepHourBelowDayAfterRounding) {
    const TimeStamp time = toTimeStamp(std::nextafter(48.0, 0.0));
    EXPECT_LT(time.getHour(), 24.f);
    EXPECT_EQ(time.getDay(), 1);
}

TEST(MWWorldToTimeStampTest, shouldCountNegativeDaysDown) {
    const TimeStamp time = toTimeStamp(-1);
    EXPECT_FLOAT_EQ(time.getHour(), 23.f);
    EXPECT_EQ(time.getDay(), -1);
}

TEST(MWWorldWriteHourTest, shouldKeepDay) {
    EXPECT_DOUBLE_EQ(writeHour(24 + 9, 11.5f), 24 + 11.5);
}

TEST(MWWorldWriteHourTest, shouldMoveDaysForHourAboveDay) {
    const TimeStamp time = toTimeStamp(writeHour(24 + 12, 25));
    EXPECT_FLOAT_EQ(time.getHour(), 1.f);
    EXPECT_EQ(time.getDay(), 2);
}

TEST(MWWorldWriteHourTest, shouldMoveSeveralDays) {
    EXPECT_EQ(toTimeStamp(writeHour(24, 49)).getDay(), 3);
}

TEST(MWWorldWriteHourTest, shouldClampNegativeHour) {
    EXPECT_DOUBLE_EQ(writeHour(24 + 5, -1), 24);
}

TEST(MWWorldWriteHourTest, shouldKeepNan) {
    EXPECT_TRUE(std::isnan(writeHour(24 + 5, std::numeric_limits<float>::quiet_NaN())));
}

// As calendar.yaml in data-mw has them
const std::vector<std::int32_t> daysPerMonth{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
const std::array<TimeVariable, DateTimeManager::TimePartCount> timeVariables{
    TimeVariable{ "GameHour", ESM::Variant(0.f) },
    TimeVariable{ "DaysPassed", ESM::Variant(1) },
    TimeVariable{ "Day", ESM::Variant(1) },
    TimeVariable{ "Month", ESM::Variant(1) },
    TimeVariable{ "Year", ESM::Variant(1) },
    TimeVariable{ "TimeScale", ESM::Variant(30.f) },
};

class MWWorldDateTimeManagerTest : public testing::Test {
protected:
    ESMStore mStore;
    Globals mGlobals;
    DateTimeManager mManager;

    void SetUp() override {
        // 9 a.m., 16 Last Seed 427, as Morrowind starts
        addGlobal(Globals::sGameHour, ESM::Variant(9.f));
        addGlobal(Globals::sDaysPassed, ESM::Variant(1));
        addGlobal(Globals::sDay, ESM::Variant(16));
        addGlobal(Globals::sMonth, ESM::Variant(7));
        addGlobal(Globals::sYear, ESM::Variant(427));
        addGlobal(Globals::sTimeScale, ESM::Variant(30.f));
        mGlobals.fill(mStore);
        mManager.setCalendar(daysPerMonth, timeVariables);
        mManager.setup(mGlobals);
    }

    void addGlobal(GlobalVariableName name, const ESM::Variant& value) {
        ESM::Global global;
        global.mId = ESM::RefId::stringRefId(name.getValue());
        global.mValue = value;
        global.mRecordFlags = 0;
        mStore.insertStatic(global);
    }

    // As World::setGlobalInt does
    void setGlobalInt(GlobalVariableName name, std::int32_t value) {
        ESM::Variant& variable = mGlobals[name];
        variable.setInteger(value);
        mManager.variableWritten(variable);
    }

    // As World::setGlobalFloat does
    void setGlobalFloat(GlobalVariableName name, float value) {
        ESM::Variant& variable = mGlobals[name];
        variable.setFloat(value);
        mManager.variableWritten(variable);
    }
};

TEST_F(MWWorldDateTimeManagerTest, shouldKeepGameTimeWhenDaysPassedIsWritten) {
    setGlobalInt(Globals::sDaysPassed, 200);
    EXPECT_EQ(mManager.getDayCounter(), 200);
    EXPECT_EQ(mGlobals[Globals::sDaysPassed].getInteger(), 200);
    EXPECT_EQ(mManager.getTimeStamp().getDay(), 1);
    EXPECT_FLOAT_EQ(mManager.getTimeStamp().getHour(), 9.f);
}

TEST_F(MWWorldDateTimeManagerTest, shouldCountDaysPassedFromWrittenValue) {
    setGlobalInt(Globals::sDaysPassed, 200);
    mManager.advanceTime(24);
    EXPECT_EQ(mGlobals[Globals::sDaysPassed].getInteger(), 201);
}

TEST_F(MWWorldDateTimeManagerTest, shouldMoveDateWhenGameHourIsWrittenPastMidnight) {
    setGlobalFloat(Globals::sGameHour, 33.f);
    EXPECT_EQ(mManager.getTimeStamp().getDay(), 2);
    EXPECT_FLOAT_EQ(mGlobals[Globals::sGameHour].getFloat(), 9.f);
    EXPECT_EQ(mGlobals[Globals::sDaysPassed].getInteger(), 2);
    EXPECT_EQ(mGlobals[Globals::sDay].getInteger(), 17);
}

TEST_F(MWWorldDateTimeManagerTest, shouldCarryDayOverEndOfMonth) {
    setGlobalInt(Globals::sDay, 40);
    EXPECT_EQ(mGlobals[Globals::sDay].getInteger(), 9);
    EXPECT_EQ(mGlobals[Globals::sMonth].getInteger(), 8);
    EXPECT_EQ(mManager.getTimeStamp().getDay(), 1);
}

TEST_F(MWWorldDateTimeManagerTest, shouldCarryDayOverEndOfYear) {
    setGlobalInt(Globals::sMonth, 11);
    setGlobalInt(Globals::sDay, 32);
    EXPECT_EQ(mGlobals[Globals::sDay].getInteger(), 1);
    EXPECT_EQ(mGlobals[Globals::sMonth].getInteger(), 0);
    EXPECT_EQ(mGlobals[Globals::sYear].getInteger(), 428);
}

TEST_F(MWWorldDateTimeManagerTest, shouldCarryMonthOverEndOfYear) {
    setGlobalInt(Globals::sMonth, 12);
    EXPECT_EQ(mGlobals[Globals::sMonth].getInteger(), 0);
    EXPECT_EQ(mGlobals[Globals::sYear].getInteger(), 428);
}

TEST_F(MWWorldDateTimeManagerTest, shouldClampDayToLengthOfMonth) {
    setGlobalInt(Globals::sDay, 31);
    setGlobalInt(Globals::sMonth, 1);
    EXPECT_EQ(mGlobals[Globals::sDay].getInteger(), 28);
    EXPECT_EQ(mGlobals[Globals::sMonth].getInteger(), 1);
}

TEST_F(MWWorldDateTimeManagerTest, shouldKeepScriptsDayWithinMonthBelow) {
    for (const std::int32_t day : { 0, -5 }) {
        setGlobalInt(Globals::sDay, day);
        EXPECT_EQ(mGlobals[Globals::sDay].getInteger(), 1);
        EXPECT_EQ(mGlobals[Globals::sMonth].getInteger(), 7);
    }
}

/// Day 1 is 16 Last Seed 427, which leaves 15 days of a month of 31. 20 days on is 5 Hearthfire; 150 on, past the
/// 30, 31, 30 and 31 days of the months to the year's end, is 13 Morning Star 428; and 20 back from there, over the
/// year's start, is 24 Evening Star 427.
TEST_F(MWWorldDateTimeManagerTest, shouldMoveDateWithPlacedGameTimeBothWays) {
    struct Placed {
        double mHours;
        std::int32_t mDay;
        std::int32_t mMonth;
        std::int32_t mYear;
    };

    for (const Placed& placed : {
             Placed{ .mHours = 21 * 24 + 6.5, .mDay = 5, .mMonth = 8, .mYear = 427 },
             Placed{ .mHours = 1 * 24 + 23.25, .mDay = 16, .mMonth = 7, .mYear = 427 },
             Placed{ .mHours = 151 * 24 + 1.0, .mDay = 13, .mMonth = 0, .mYear = 428 },
             Placed{ .mHours = 131 * 24 + 1.0, .mDay = 24, .mMonth = 11, .mYear = 427 },
             Placed{ .mHours = 151 * 24 + 0.0, .mDay = 13, .mMonth = 0, .mYear = 428 },
             Placed{ .mHours = 1 * 24 + 9.0, .mDay = 16, .mMonth = 7, .mYear = 427 },
             Placed{ .mHours = 0.0, .mDay = 15, .mMonth = 7, .mYear = 427 },
         }) {
        SCOPED_TRACE(placed.mHours);
        mManager.setGameTime(placed.mHours * 3600.0);

        const std::int32_t days = static_cast<std::int32_t>(placed.mHours) / 24;
        EXPECT_DOUBLE_EQ(mManager.getGameTime(), placed.mHours * 3600.0);
        EXPECT_EQ(mManager.getTimeStamp().getDay(), days);
        EXPECT_FLOAT_EQ(mGlobals[Globals::sGameHour].getFloat(), static_cast<float>(placed.mHours - days * 24.0));
        EXPECT_EQ(mGlobals[Globals::sDaysPassed].getInteger(), days);
        EXPECT_EQ(mGlobals[Globals::sDay].getInteger(), placed.mDay);
        EXPECT_EQ(mGlobals[Globals::sMonth].getInteger(), placed.mMonth);
        EXPECT_EQ(mGlobals[Globals::sYear].getInteger(), placed.mYear);
    }
}

TEST_F(MWWorldDateTimeManagerTest, shouldKeepDayCountersShiftWhenGameTimeIsPlaced) {
    setGlobalInt(Globals::sDaysPassed, 200);
    mManager.setGameTime((3 * 24 + 9) * 3600.0);
    EXPECT_EQ(mGlobals[Globals::sDaysPassed].getInteger(), 202);
    mManager.setGameTime(9 * 3600.0);
    EXPECT_EQ(mGlobals[Globals::sDaysPassed].getInteger(), 199);
}

TEST_F(MWWorldDateTimeManagerTest, shouldKeepTimeFromTimeRecord) {
    setGlobalInt(Globals::sDaysPassed, 200);
    mManager.advanceTime(30.5);
    setGlobalInt(Globals::sDay, 3);
    setGlobalFloat(Globals::sTimeScale, 10.f);

    auto stream = std::make_unique<std::stringstream>();
    ESM::ESMWriter writer;
    writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
    writer.save(*stream);
    mManager.write(writer);

    // As a game is loaded: the time comes from the content first, then from the save.
    Globals globals;
    globals.fill(mStore);
    DateTimeManager loaded;
    loaded.setCalendar(daysPerMonth, timeVariables);
    loaded.setup(globals);

    ESM::ESMReader reader;
    reader.open(std::move(stream), "time-record");
    ASSERT_EQ(reader.getRecName().toInt(), ESM::REC_TIME);
    reader.getRecHeader();
    loaded.readRecord(reader);
    loaded.saveLoaded(globals);

    EXPECT_DOUBLE_EQ(loaded.getGameTime(), (33 + 30.5) * 3600);
    EXPECT_EQ(loaded.getDayCounter(), 201);
    EXPECT_FLOAT_EQ(loaded.getGameTimeScale(), 10.f);
    EXPECT_FLOAT_EQ(globals[Globals::sGameHour].getFloat(), 15.5f);
    EXPECT_EQ(globals[Globals::sDaysPassed].getInteger(), 201);
    EXPECT_EQ(globals[Globals::sDay].getInteger(), 3);
    EXPECT_EQ(globals[Globals::sMonth].getInteger(), 7);
    EXPECT_EQ(globals[Globals::sYear].getInteger(), 427);
    EXPECT_FLOAT_EQ(globals[Globals::sTimeScale].getFloat(), 10.f);
}

/// A calendar of months of 10, 20 and 5 days, no part of the time shown by a variable: day 1 is 1st of the first month
/// of year 1. A day back wraps to the last day of the last month of year 0; 35 days on, past all three months, is the
/// 1st of the first month of year 2.
TEST(MWWorldDateTimeManagerCalendarTest, shouldWrapDateOverTheCalendarsOwnMonthsBothWays) {
    const std::array<TimeVariable, DateTimeManager::TimePartCount> defaults{
        TimeVariable{ "", ESM::Variant(0.f) },
        TimeVariable{ "", ESM::Variant(1) },
        TimeVariable{ "", ESM::Variant(1) },
        TimeVariable{ "", ESM::Variant(0) },
        TimeVariable{ "", ESM::Variant(1) },
        TimeVariable{ "", ESM::Variant(30.f) },
    };
    Globals globals;
    DateTimeManager manager;
    manager.setCalendar({ 10, 20, 5 }, defaults);
    manager.setup(globals);

    manager.setGameTime(0.0);
    EXPECT_EQ(manager.getEpochTimeStamp().mDay, 5);
    EXPECT_EQ(manager.getEpochTimeStamp().mMonth, 2);
    EXPECT_EQ(manager.getEpochTimeStamp().mYear, 0);

    manager.setGameTime(36 * 24 * 3600.0);
    EXPECT_EQ(manager.getEpochTimeStamp().mDay, 1);
    EXPECT_EQ(manager.getEpochTimeStamp().mMonth, 0);
    EXPECT_EQ(manager.getEpochTimeStamp().mYear, 2);
}
} // namespace
} // namespace MWWorld
