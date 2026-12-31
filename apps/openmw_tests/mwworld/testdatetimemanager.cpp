#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <sstream>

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
/// **A jump is a move past the frame's own step, either way round the day.** A frame of a
/// sixtieth of a second at the game's thirty to one is 1/7200 of an hour. A script holding
/// the hour writes it back one step, the float's rounding included — at 23.9, a float's
/// spacing is 2^-19 of an hour — and that is no jump; `set gamehour to 21` from noon is
/// nine hours, and so is the way from 23 to 2 round midnight, three hours. A frame that did
/// not move the clock jumps at anything past the float's rounding.
TEST(MWWorldClockJumpTest, aWriteJumpsTheClockWhereItMovesItPastTheFramesStep) {
    constexpr double step = 1.0 / 7200.0;

    const float held = 23.9f;
    const auto stepped = static_cast<float>(static_cast<double>(held) + step);
    EXPECT_FALSE(DateTimeManager::jumps(stepped, held, step)) << "a held hour cut every frame";
    EXPECT_FALSE(DateTimeManager::jumps(held, held, 0.0)) << "the same hour written again";

    EXPECT_TRUE(DateTimeManager::jumps(12.0f, 21.0f, step));
    EXPECT_TRUE(DateTimeManager::jumps(23.0f, 2.0f, step)) << "round midnight is three hours";
    EXPECT_TRUE(DateTimeManager::jumps(2.0f, 23.0f, step)) << "and three hours the other way";
    EXPECT_TRUE(DateTimeManager::jumps(12.0f, 12.0f + 2.0f * static_cast<float>(step), step))
        << "two frames' worth in one";
    EXPECT_FALSE(DateTimeManager::jumps(0.0f, 23.99999f, step)) << "a step back across midnight";
}

/// **The watch holds each frame's hour against the last frame's**, whoever wrote it: the
/// first frame after a reset has nothing to hold against; a frame that advanced the clock
/// its step, and one that held it, are no jump; a frame after `set gamehour to 21`, or after
/// a Lua script wrote it while the last frame drew, is. **A write within a quarter of an hour
/// of the frame's step is none** (`HourWatch::sStepPastHours`): a minute passed as a container
/// closes, a quarter of an hour to the float's spacing, and the same back across midnight; a
/// sixteenth of an hour more is one.
TEST(MWWorldClockJumpTest, theWatchHoldsEachFramesHourAgainstTheLastFrames) {
    constexpr double step = 1.0 / 7200.0;
    HourWatch watch;
    EXPECT_FALSE(watch.jumped(12.0f, step)) << "nothing seen yet";
    EXPECT_FALSE(watch.jumped(static_cast<float>(12.0 + step), step)) << "one frame's step";
    EXPECT_FALSE(watch.jumped(static_cast<float>(12.0 + step), step)) << "a held hour";
    EXPECT_TRUE(watch.jumped(21.0f, step)) << "set gamehour to 21";
    EXPECT_FALSE(watch.jumped(static_cast<float>(21.0 + step), step)) << "and on from there";
    EXPECT_FALSE(watch.jumped(21.0f + 1.0f / 60.0f, step)) << "a minute a script passed";
    EXPECT_FALSE(watch.jumped(21.25f, step)) << "a quarter of an hour less the minute";
    EXPECT_FALSE(watch.jumped(21.5f, step)) << "a quarter of an hour";
    EXPECT_TRUE(watch.jumped(21.8125f, step)) << "a quarter and a sixteenth";
    watch.reset();
    EXPECT_FALSE(watch.jumped(23.9f, step));
    EXPECT_FALSE(watch.jumped(0.1f, step)) << "a fifth of an hour across midnight";
    EXPECT_TRUE(watch.jumped(23.8f, step)) << "three tenths back across it";
    watch.reset();
    EXPECT_FALSE(watch.jumped(3.0f, step)) << "a load, which is a cut of its own";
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
} // namespace
} // namespace MWWorld
