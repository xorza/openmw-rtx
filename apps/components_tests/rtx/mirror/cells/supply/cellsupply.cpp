#include <cstdint>
#include <initializer_list>
#include <set>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>
#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/bound.hpp>
#include <apps/components_tests/rtx/support/fakecontent.hpp>
#include <apps/components_tests/rtx/support/fakeland.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/mirror/cells/read/cellworld.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>
#include <components/rtx/mirror/cells/supply/cellsupply.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// **What the frame gives back is handed at once, into room the reader made when it lent it.** A cell given
        /// back while the reader waits with nothing to read lands in the list its read was filed beside. Two more
        /// are read and adopted and the reader is then held inside a third: each is handed by its own publish, the
        /// second while the reader has not taken the first, into the list that changed places with that one. No
        /// publish reaches the heap: a list grown where it is handed grew by how far the reader lagged. Nothing is
        /// lost on the way: the two reads after are made in the two cells given back, and in no new one.
        TEST(RtxCellSupplyTest, whatIsGivenBackIsHandedAtOnceIntoRoomTheReaderMade)
        {
            ArmedLand land;
            FewStatics storage;
            FewContent content;
            CellSupply supply;
            supply.follow(CellWorld{
                .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId,
                .mMask = ~0u,
            });

            // A band of the eye's cell alone, the eye `column` cells east.
            CellsDropped dropped;
            std::vector<PreparedCell*> read;
            std::vector<PreparedGrass*> grass;
            const auto ask = [&](const std::int32_t column) {
                supply.retarget(
                    CellTarget{ .mGrid = CellGrid(sCellSize),
                        .mEye = osg::Vec3f((static_cast<float>(column) + 0.5f) * sCellSize, 0.5f * sCellSize, 0.0f),
                        .mBand = 0.25f * sCellSize,
                        .mKept = 1.25f * sCellSize,
                        .mGrassBand = 0.0f,
                        .mGrassKept = 0.0f,
                        .mPredicted = {},
                        .mActiveGrid = {} },
                    dropped);
            };
            const auto adopt = [&]() -> PreparedCell* {
                if (!supply.awaitFiledFor(
                        std::chrono::duration_cast<std::chrono::milliseconds>(Testing::sHandOverPatience)))
                    return nullptr;
                read.clear();
                supply.collectFiled(read, grass);
                return supply.adoptCell();
            };

            ask(-10);
            PreparedCell* const early = adopt();
            ASSERT_NE(early, nullptr);
            supply.giveBack().mCells.push_back(early);
            EXPECT_EQ(Testing::allocationsIn([&] { supply.publish(); }), 0u);

            ask(0);
            PreparedCell* const first = adopt();
            ask(10);
            PreparedCell* const second = adopt();
            ASSERT_NE(first, nullptr);
            ASSERT_NE(second, nullptr);
            ASSERT_NE(first, second);

            land.mArmed = true;
            ask(20);
            ASSERT_TRUE(land.mEntered.try_acquire_for(Testing::sHandOverPatience)) << "the reader never read";

            for (PreparedCell* const lent : { first, second })
            {
                supply.giveBack().mCells.push_back(lent);
                EXPECT_EQ(Testing::allocationsIn([&] { supply.publish(); }), 0u);
                EXPECT_TRUE(supply.giveBack().empty()) << "a cell given back waited for the reader";
            }

            land.mLetGo.release();
            PreparedCell* const third = adopt();
            ASSERT_NE(third, nullptr);
            EXPECT_NE(third, first) << "read into a cell the reader had not been given back";
            EXPECT_NE(third, second);

            ask(30);
            PreparedCell* const fourth = adopt();
            ask(40);
            PreparedCell* const fifth = adopt();
            ASSERT_NE(fourth, nullptr);
            ASSERT_NE(fifth, nullptr);
            EXPECT_EQ((std::set<PreparedCell*>{ fourth, fifth }), (std::set<PreparedCell*>{ first, second }))
                << "a cell given back was lost on its way";

            for (PreparedCell* const lent : { third, fourth, fifth })
                supply.giveBack().mCells.push_back(lent);
            supply.publish();
        }

        /// **A read no band keeps as it ends is given back and never handed, and the reader reads on.** The thread is
        /// held inside the eye's cell while the eye leaves for a cell ten away, past what the band keeps; let go, it
        /// files the new band's cell and nothing of the old one.
        TEST(RtxCellSupplyTest, aReadNoBandKeepsAsItEndsIsGivenBackAndTheReaderReadsOn)
        {
            FakeLand land;
            FewStatics storage;
            HeldContent content;
            CellSupply supply;
            supply.follow(CellWorld{
                .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId,
                .mMask = ~0u,
            });

            // A band of the eye's cell alone.
            const auto at = [&](const osg::Vec2i& cell) {
                return CellTarget{ .mGrid = CellGrid(sCellSize),
                    .mEye = osg::Vec3f((static_cast<float>(cell.x()) + 0.5f) * sCellSize,
                        (static_cast<float>(cell.y()) + 0.5f) * sCellSize, 0.0f),
                    .mBand = 0.25f * sCellSize,
                    .mKept = 1.25f * sCellSize,
                    .mGrassBand = 0.0f,
                    .mGrassKept = 0.0f,
                    .mPredicted = {},
                    .mActiveGrid = {} };
            };
            CellsDropped dropped;
            EXPECT_FALSE(supply.awaitFiledFor(std::chrono::milliseconds(0))) << "nothing asked, nothing on its way";
            supply.retarget(at(osg::Vec2i(0, 0)), dropped);
            ASSERT_TRUE(content.mEntered.try_acquire_for(Testing::sHandOverPatience)) << "the reader never read";
            EXPECT_FALSE(supply.awaitFiledFor(std::chrono::milliseconds(1))) << "a read in hand, and none filed yet";
            supply.retarget(at(osg::Vec2i(10, 0)), dropped);
            EXPECT_TRUE(dropped.mCells.empty());
            content.mLetGo.release();

            // **A frame that waits is woken by the read it waits for**, well inside its patience.
            EXPECT_TRUE(supply.awaitFiledFor(
                std::chrono::duration_cast<std::chrono::milliseconds>(Testing::sHandOverPatience)));
            supply.awaitOwed(ReadKind::Cell);
            std::vector<PreparedCell*> read;
            std::vector<PreparedGrass*> grass;
            supply.collectFiled(read, grass);
            ASSERT_EQ(read.size(), 1u) << "the cell in hand was handed";
            EXPECT_EQ(read[0]->mCell, osg::Vec2i(10, 0));
            EXPECT_TRUE(grass.empty());
            EXPECT_EQ(supply.adoptCell(), read[0]);
            supply.giveBack().mCells.push_back(read[0]);
            supply.publish();
        }
    }
}
