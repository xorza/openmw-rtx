#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/view/viewschedule.hpp>

namespace MWRender
{
    namespace
    {
        /// What a schedule's view is asked, written down: whether it is of the world and waits for
        /// its ground, and what became of it. One may forget another from inside its draw, as a
        /// view the GUI lets go of while its picture is drawn does.
        struct FakeView
        {
            bool mWorld = false;
            bool mWaits = false;
            std::int32_t mDrawn = 0;
            bool mAbandoned = false;
            ViewSchedule<FakeView>* mSchedule = nullptr;
            FakeView* mForgets = nullptr;

            /// How many more draws it asks for from inside its own, as a picture awaiting its images
            /// does (`TracedView::draw`).
            std::int32_t mAgain = 0;

            /// Whether its scene holds room up, and how often it was handed over with no picture drawn.
            bool mHolds = false;
            std::int32_t mHanded = 0;

            bool isOfWorld() const { return mWorld; }
            bool holdsRoom() const { return mHolds; }
            void handOver(std::vector<const FakeView*>& order)
            {
                ++mHanded;
                order.push_back(this);
            }
            bool waitsForGround(const std::int32_t& /*ground*/) const { return mWaits; }
            void abandon() { mAbandoned = true; }

            void draw(const std::int32_t& /*ground*/, std::vector<const FakeView*>& order)
            {
                ++mDrawn;
                order.push_back(this);
                if (mForgets != nullptr)
                    mSchedule->forget(*mForgets);
                if (mAgain > 0)
                {
                    --mAgain;
                    mSchedule->redraw(*this);
                }
            }
        };

        constexpr std::int32_t sGround = 0;

        /// **Every subject and up to the budget of the world, in the order asked**: three tiles and
        /// a doll under a budget of two draw the first two tiles and the doll, and the third tile
        /// the flush after. A view asked twice is drawn once.
        TEST(ViewScheduleTest, aFlushDrawsEverySubjectAndTheWorldUpToItsBudget)
        {
            ViewSchedule<FakeView> schedule;
            FakeView first{ .mWorld = true };
            FakeView second{ .mWorld = true };
            FakeView third{ .mWorld = true };
            FakeView doll;
            for (FakeView* view : { &first, &second, &third, &doll, &first })
                schedule.redraw(*view);

            std::vector<const FakeView*> order;
            schedule.draw(2, sGround, order);
            EXPECT_EQ(order, (std::vector<const FakeView*>{ &first, &second, &doll }));
            EXPECT_TRUE(schedule.hasDeferred());
            EXPECT_FALSE(schedule.isDrawing());

            order.clear();
            schedule.draw(2, sGround, order);
            EXPECT_EQ(order, (std::vector<const FakeView*>{ &third }));
            EXPECT_FALSE(schedule.hasDeferred());
            EXPECT_EQ(first.mDrawn, 1) << "a view asked twice was drawn twice";
        }

        /// **A tile whose ground has not stood waits and counts nothing**: under a budget of one,
        /// the tile behind it is drawn in its place, and it is drawn once its ground stands.
        TEST(ViewScheduleTest, aPictureOfTheWorldWaitsForItsGroundOutsideTheBudget)
        {
            ViewSchedule<FakeView> schedule;
            FakeView waiting{ .mWorld = true, .mWaits = true };
            FakeView ready{ .mWorld = true };
            schedule.redraw(waiting);
            schedule.redraw(ready);

            std::vector<const FakeView*> order;
            schedule.draw(1, sGround, order);
            EXPECT_EQ(order, (std::vector<const FakeView*>{ &ready }));

            waiting.mWaits = false;
            order.clear();
            schedule.draw(1, sGround, order);
            EXPECT_EQ(order, (std::vector<const FakeView*>{ &waiting }));
        }

        /// **A view forgotten inside a flush is not drawn**, by the view drawn before it, and the
        /// walk goes on to the one after.
        TEST(ViewScheduleTest, aViewForgottenInsideAFlushIsNotDrawn)
        {
            ViewSchedule<FakeView> schedule;
            FakeView gone;
            FakeView after;
            FakeView forgetting{ .mSchedule = &schedule, .mForgets = &gone };
            for (FakeView* view : { &forgetting, &gone, &after })
                schedule.redraw(*view);

            std::vector<const FakeView*> order;
            schedule.draw(4, sGround, order);
            EXPECT_EQ(order, (std::vector<const FakeView*>{ &forgetting, &after }));
            EXPECT_EQ(gone.mDrawn, 0);
        }

        /// **A view that asks again inside its draw is drawn once a flush**: a doll asking for two
        /// more draws is drawn in this flush and the next two, and in no flush after.
        TEST(ViewScheduleTest, aViewAskingAgainInsideItsDrawIsDrawnInTheNextFlush)
        {
            ViewSchedule<FakeView> schedule;
            FakeView doll{ .mSchedule = &schedule, .mAgain = 2 };
            schedule.redraw(doll);

            std::vector<const FakeView*> order;
            for (std::int32_t flush = 0; flush < 4; ++flush)
                schedule.draw(4, sGround, order);
            EXPECT_EQ(doll.mDrawn, 3);
            EXPECT_FALSE(schedule.hasDeferred());
        }

        /// **A view that holds room up is handed over though nothing draws it, and one about to be drawn is not handed
        /// over twice**: of three dolls alive, one holds nothing, one holds room up and is not asked for, and one holds
        /// room up and is queued. The idle one is handed over, in every frame it holds room; the queued one is left to
        /// its draw, which hands it over itself; the first is neither.
        TEST(ViewScheduleTest, aViewThatHoldsRoomIsHandedOverThoughNothingDrawsIt)
        {
            using Follows = ViewSchedule<FakeView>::Follows;
            ViewSchedule<FakeView> schedule;
            FakeView still;
            FakeView idle{ .mHolds = true };
            FakeView queued{ .mHolds = true };
            const std::vector<FakeView*> alive{ &still, &idle, &queued };
            schedule.redraw(queued);

            std::vector<const FakeView*> handed;
            schedule.handOverHolding(alive, Follows::Flush, handed);
            EXPECT_EQ(handed, (std::vector<const FakeView*>{ &idle }));
            std::vector<const FakeView*> drawn;
            schedule.draw(4, sGround, drawn);
            EXPECT_EQ(drawn, (std::vector<const FakeView*>{ &queued }));

            // The flush drew the queued one: it holds room still and nothing asks for it, so the next frame hands it
            // over; the idle one no longer holds any.
            idle.mHolds = false;
            schedule.handOverHolding(alive, Follows::Flush, handed);
            EXPECT_EQ(handed, (std::vector<const FakeView*>{ &idle, &queued }));
            EXPECT_EQ(still.mHanded, 0);
            EXPECT_EQ(idle.mHanded, 1);
            EXPECT_EQ(queued.mHanded, 1);
        }

        /// **A frame with no flush behind it hands a queued view over too**, which stays queued for its picture: one
        /// that holds room and is queued, one that holds room and is not, and one queued that holds none, which is
        /// left.
        TEST(ViewScheduleTest, aFrameWithNoFlushHandsAQueuedViewOverAndKeepsItQueued)
        {
            using Follows = ViewSchedule<FakeView>::Follows;
            ViewSchedule<FakeView> schedule;
            FakeView queued{ .mHolds = true };
            FakeView idle{ .mHolds = true };
            FakeView queuedStill;
            const std::vector<FakeView*> alive{ &queued, &idle, &queuedStill };
            schedule.redraw(queued);
            schedule.redraw(queuedStill);

            std::vector<const FakeView*> handed;
            schedule.handOverHolding(alive, Follows::Flush, handed);
            EXPECT_EQ(handed, (std::vector<const FakeView*>{ &idle }));

            handed.clear();
            schedule.handOverHolding(alive, Follows::Nothing, handed);
            EXPECT_EQ(handed, (std::vector<const FakeView*>{ &queued, &idle }));

            std::vector<const FakeView*> drawn;
            schedule.draw(4, sGround, drawn);
            EXPECT_EQ(drawn, (std::vector<const FakeView*>{ &queued, &queuedStill }));
        }

        /// **Leaving the scene gives up the world's pictures and keeps the subjects'.**
        TEST(ViewScheduleTest, leavingTheSceneGivesUpTheWorldsPicturesAlone)
        {
            ViewSchedule<FakeView> schedule;
            FakeView tile{ .mWorld = true };
            FakeView doll;
            schedule.redraw(tile);
            schedule.redraw(doll);

            schedule.leaveScene();
            EXPECT_TRUE(tile.mAbandoned);
            EXPECT_FALSE(doll.mAbandoned);

            std::vector<const FakeView*> order;
            schedule.draw(4, sGround, order);
            EXPECT_EQ(order, (std::vector<const FakeView*>{ &doll }));
        }
    }
}
