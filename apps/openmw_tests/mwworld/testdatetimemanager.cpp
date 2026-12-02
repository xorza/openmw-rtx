#include <gtest/gtest.h>

#include <apps/openmw/mwworld/datetimemanager.hpp>

namespace MWWorld
{
    namespace
    {
        /// **A jump is a move past the frame's own step, either way round the day.** A frame of a
        /// sixtieth of a second at the game's thirty to one is 1/7200 of an hour. A script holding
        /// the hour writes it back one step, the float's rounding included — at 23.9, a float's
        /// spacing is 2^-19 of an hour — and that is no jump; `set gamehour to 21` from noon is
        /// nine hours, and so is the way from 23 to 2 round midnight, three hours. A frame that did
        /// not move the clock jumps at anything past the float's rounding.
        TEST(MWWorldDateTimeManagerTest, aWriteJumpsTheClockWhereItMovesItPastTheFramesStep)
        {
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
        TEST(MWWorldDateTimeManagerTest, theWatchHoldsEachFramesHourAgainstTheLastFrames)
        {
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
    }
}
