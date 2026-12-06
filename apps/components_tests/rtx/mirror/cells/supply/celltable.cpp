#include <array>
#include <cstddef>
#include <deque>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>
#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>
#include <components/rtx/mirror/cells/supply/cellsupply.hpp>
#include <components/rtx/mirror/cells/supply/celltable.hpp>

namespace Rtx
{
    namespace
    {
        constexpr float sCell = 8192.0f;

        /// The eye at the middle of `cell`, its band one cell wide and its groundcover's under half a cell: the eye's
        /// cell, its four sides half a cell off and its four corners `sqrt(0.5) ≈ 0.71` of a cell off are within the
        /// band; a cell two off, 1.5 cells away, is not. The groundcover's holds the eye's cell alone.
        CellTarget targetAt(const osg::Vec2i& cell)
        {
            return CellTarget{
                .mGrid = CellGrid(sCell),
                .mEye = osg::Vec3f(
                    (static_cast<float>(cell.x()) + 0.5f) * sCell, (static_cast<float>(cell.y()) + 0.5f) * sCell, 0.0f),
                .mBand = sCell,
                .mKept = 2.0f * sCell,
                .mGrassBand = 0.4f * sCell,
                .mGrassKept = 1.4f * sCell,
                .mPredicted = {},
                .mActiveGrid = {},
            };
        }

        /// The band's nine cells in the order the reader takes them: the eye's, then its sides at a distance of a half
        /// squared, then its corners at a half squared on each axis, each run by the cell's own order.
        const std::array<osg::Vec2i, 9> sNearestFirst{ osg::Vec2i(0, 0), osg::Vec2i(-1, 0), osg::Vec2i(0, -1),
            osg::Vec2i(0, 1), osg::Vec2i(1, 0), osg::Vec2i(-1, -1), osg::Vec2i(-1, 1), osg::Vec2i(1, -1),
            osg::Vec2i(1, 1) };

        struct RtxCellTableTest : ::testing::Test
        {
            CellTable mTable;
            CellReturns mBack;
            CellsDropped mDropped;
            std::array<PreparedCell, 32> mCells;
            std::array<PreparedGrass, 4> mGrass;
            std::size_t mUsed = 0;

            /// Picks the next read, which is a cell's, and files it.
            osg::Vec2i readNextCell()
            {
                const std::optional<CellPick> pick = mTable.pick();
                EXPECT_TRUE(pick.has_value());
                EXPECT_EQ(pick->mKind, ReadKind::Cell);
                PreparedCell& read = mCells.at(mUsed++);
                read.mCell = pick->mCell;
                EXPECT_TRUE(mTable.file(*pick, read));
                return pick->mCell;
            }
        };

        /// **A band wants its cells nearest first, and the reader takes the groundcover first**: the eye's cell's
        /// groundcover, then the nine cells in `sNearestFirst`'s order, and nothing past the band.
        TEST_F(RtxCellTableTest, aBandWantsItsCellsNearestFirstAndTheReaderTakesTheGroundcoverFirst)
        {
            mTable.retarget(targetAt(osg::Vec2i(0, 0)), mBack, mDropped);

            const std::optional<CellPick> grass = mTable.pick();
            ASSERT_TRUE(grass.has_value());
            EXPECT_EQ(grass->mKind, ReadKind::Grass);
            EXPECT_EQ(grass->mCell, osg::Vec2i(0, 0));

            std::vector<osg::Vec2i> taken;
            while (const std::optional<CellPick> pick = mTable.pick())
            {
                EXPECT_EQ(pick->mKind, ReadKind::Cell);
                taken.push_back(pick->mCell);
            }
            EXPECT_EQ(taken, std::vector<osg::Vec2i>(sNearestFirst.begin(), sNearestFirst.end()));
            EXPECT_FALSE(mTable.canPick()) << "every read is in hand";
        }

        /// **The reader waits at `sReadAheadMost` reads the frame has not adopted**, and a read nearer than every one
        /// of its kind waiting is taken past it: eight of the nine filed, the ninth waits; one adopted, it is taken.
        /// The eye moved two cells east, its own new cell is nearer than every read waiting, and is taken at once.
        ///
        /// **How many reads a collect finds is no collect's allocation**: the first, of one cell, makes room for
        /// every record's, and the six filed before the next reach the heap for none.
        TEST_F(RtxCellTableTest, theReaderWaitsAtTheBoundButForAReadNearerThanEveryOneWaiting)
        {
            static_assert(CellTable::sReadAheadMost == 8);
            mTable.retarget(targetAt(osg::Vec2i(0, 0)), mBack, mDropped);
            const std::optional<CellPick> grass = mTable.pick();
            ASSERT_TRUE(grass.has_value());
            ASSERT_TRUE(mTable.file(*grass, mGrass[0]));

            EXPECT_EQ(readNextCell(), sNearestFirst[0]);
            std::vector<PreparedCell*> cells;
            std::vector<PreparedGrass*> grasses;
            mTable.collectFiled(cells, grasses);
            ASSERT_EQ(cells.size(), 1u);
            ASSERT_EQ(grasses.size(), 1u);
            PreparedCell* const nearestRead = cells[0];

            // The groundcover is one of the eight.
            for (std::size_t at = 1; at < 7; ++at)
                EXPECT_EQ(readNextCell(), sNearestFirst[at]);
            EXPECT_FALSE(mTable.canPick()) << "eight wait, and the next is past every one of them";
            EXPECT_FALSE(mTable.pick().has_value());

            cells.clear();
            grasses.clear();
            EXPECT_EQ(Testing::allocationsIn([&] { mTable.collectFiled(cells, grasses); }), 0u);
            ASSERT_EQ(cells.size(), 6u);
            EXPECT_TRUE(grasses.empty());
            EXPECT_EQ(mTable.adoptCell(), nearestRead) << "the nearest read, adopted";
            EXPECT_EQ(readNextCell(), sNearestFirst[7]);
            EXPECT_FALSE(mTable.canPick());

            // From the middle of (2, 0): its own cell is fresh and nearest; (1, 0) is read at half a cell and (0, 0)
            // stands at 1.5 cells, within the two the band keeps.
            mTable.retarget(targetAt(osg::Vec2i(2, 0)), mBack, mDropped);
            const std::optional<CellPick> nearest = mTable.pick();
            ASSERT_TRUE(nearest.has_value());
            EXPECT_EQ(nearest->mCell, osg::Vec2i(2, 0));
            EXPECT_EQ(nearest->mKind, ReadKind::Grass) << "its groundcover first";
        }

        /// **What a band lets go of goes back by who knew it, and no read waits outside the bands.** The eye two cells
        /// east, the new band wants (1, 0), keeps (0, y) at a cell and a half and is past (-1, 0): the read it wants
        /// waits, the cell stood within its keep stays stood, and every other read goes back though the band keeps
        /// its cell, one the frame counted to `dropped` and one it never counted straight back with its holds. A read
        /// in hand as its band leaves is filed as no band's and given back by the reader. Ten cells east, the cells
        /// stood are past the band's keep and stood no longer.
        TEST_F(RtxCellTableTest, whatABandLetsGoOfGoesBackByWhoKnewIt)
        {
            mTable.retarget(targetAt(osg::Vec2i(0, 0)), mBack, mDropped);
            ASSERT_TRUE(mTable.pick().has_value()) << "the groundcover";
            EXPECT_EQ(readNextCell(), osg::Vec2i(0, 0));
            EXPECT_EQ(readNextCell(), osg::Vec2i(-1, 0));
            const std::optional<CellPick> inHand = mTable.pick();
            ASSERT_TRUE(inHand.has_value());
            EXPECT_EQ(inHand->mCell, osg::Vec2i(0, -1));

            std::vector<PreparedCell*> cells;
            std::vector<PreparedGrass*> grasses;
            mTable.collectFiled(cells, grasses);
            ASSERT_EQ(cells.size(), 2u) << "(0, 0) and (-1, 0), counted";
            EXPECT_EQ(mTable.adoptCell(), cells[0]);
            EXPECT_EQ(mTable.countStood(ReadKind::Cell), 1u);
            EXPECT_EQ(readNextCell(), osg::Vec2i(0, 1)) << "filed after the count, so never counted";
            EXPECT_EQ(readNextCell(), osg::Vec2i(1, 0));

            mTable.retarget(targetAt(osg::Vec2i(2, 0)), mBack, mDropped);
            ASSERT_EQ(mDropped.mCells.size(), 1u);
            EXPECT_EQ(mDropped.mCells[0]->mCell, osg::Vec2i(-1, 0)) << "counted, so the frame's to give back";
            ASSERT_EQ(mBack.mCells.size(), 1u);
            EXPECT_EQ(mBack.mCells[0]->mCell, osg::Vec2i(0, 1)) << "kept and not wanted, never counted: straight back";
            EXPECT_EQ(mTable.countStood(ReadKind::Cell), 1u) << "the stood cell, within what the band keeps";

            PreparedCell late;
            late.mCell = inHand->mCell;
            EXPECT_FALSE(mTable.file(*inHand, late)) << "in hand as its band left, so the reader's to give back";

            cells.clear();
            mTable.collectFiled(cells, grasses);
            ASSERT_EQ(cells.size(), 1u);
            EXPECT_EQ(cells[0]->mCell, osg::Vec2i(1, 0)) << "the one read both bands want";
            EXPECT_EQ(mTable.adoptCell(), cells[0]);
            EXPECT_EQ(mTable.adoptCell(), nullptr) << "a read waits that no band wants";
            EXPECT_FALSE(mTable.hasRead());

            mTable.retarget(targetAt(osg::Vec2i(10, 0)), mBack, mDropped);
            EXPECT_EQ(mDropped.mCells.size(), 1u);
            EXPECT_EQ(mBack.mCells.size(), 1u);
            EXPECT_EQ(mTable.countStood(ReadKind::Cell), 0u) << "the stood cells, let go";
            EXPECT_EQ(mTable.findOwed(ReadKind::Cell), std::optional<std::size_t>(0)) << "the new band's nearest";
        }

        /// **A predicted band's cells are wanted after the eye's, and kept as the eye's are**: the eye at (0, 0) and a
        /// prediction at (10, 0), each band nine cells; the eye's nine are read first, then the prediction's, its own
        /// cell first. The prediction gone, its cells are wanted no more, and one read and adopted is let go of.
        TEST_F(RtxCellTableTest, aPredictedBandsCellsAreWantedAfterTheEyes)
        {
            CellTarget target = targetAt(osg::Vec2i(0, 0));
            target.mGrassBand = 0.0f;
            target.mGrassKept = 0.0f;
            target.predict(std::array{ targetAt(osg::Vec2i(10, 0)).mEye });
            mTable.retarget(target, mBack, mDropped);

            std::vector<osg::Vec2i> taken;
            std::vector<PreparedCell*> cells;
            std::vector<PreparedGrass*> grasses;
            for (std::size_t at = 0; at < 2 * sNearestFirst.size(); ++at)
            {
                taken.push_back(readNextCell());
                mTable.collectFiled(cells, grasses);
                ASSERT_NE(mTable.adoptCell(), nullptr);
            }
            EXPECT_FALSE(mTable.canPick()) << "both bands read";
            for (std::size_t at = 0; at < sNearestFirst.size(); ++at)
            {
                EXPECT_EQ(taken[at], sNearestFirst[at]);
                EXPECT_EQ(taken[sNearestFirst.size() + at], sNearestFirst[at] + osg::Vec2i(10, 0));
            }

            target.predict({});
            mTable.retarget(target, mBack, mDropped);
            EXPECT_EQ(mTable.countStood(ReadKind::Cell), 9u) << "the prediction's nine let go";
            EXPECT_TRUE(mDropped.mCells.empty()) << "stood, so the frame's placer lets go of them";
        }

        /// **A target keeps the two predicted centres nearest its eye, and the table wants their bands and no
        /// third's**: of centres at (10, 0), (20, 0) and (30, 0) an eye at the origin keeps the first two, the nearer
        /// first whatever order they came in, and with the eye's own band 27 cells are wanted, where every view the
        /// game preloaded into was a band read and held. The eye at (26, 0), the third is the nearest and the first
        /// is the one let go; of two as near, the earlier is kept ahead.
        TEST_F(RtxCellTableTest, aTargetKeepsTheTwoPredictedCentresNearestItsEye)
        {
            static_assert(CellTarget::sCentresMost == 2);
            const std::array<osg::Vec3f, 3> centres{ targetAt(osg::Vec2i(30, 0)).mEye, targetAt(osg::Vec2i(10, 0)).mEye,
                targetAt(osg::Vec2i(20, 0)).mEye };
            CellTarget target = targetAt(osg::Vec2i(0, 0));
            target.mGrassBand = 0.0f;
            target.mGrassKept = 0.0f;
            target.predict(centres);
            ASSERT_EQ(target.predicted().size(), 2u);
            EXPECT_EQ(target.predicted()[0], centres[1]);
            EXPECT_EQ(target.predicted()[1], centres[2]);
            EXPECT_TRUE(target.wants(osg::Vec2i(20, 0)));
            EXPECT_FALSE(target.wants(osg::Vec2i(30, 0)));

            mTable.retarget(target, mBack, mDropped);
            std::size_t wanted = 0;
            while (mTable.pick().has_value())
                ++wanted;
            EXPECT_EQ(wanted, 27u) << "the eye's nine and nine a centre kept";

            CellTarget moved = targetAt(osg::Vec2i(26, 0));
            moved.predict(centres);
            ASSERT_EQ(moved.predicted().size(), 2u);
            EXPECT_EQ(moved.predicted()[0], centres[0]) << "four cells off";
            EXPECT_EQ(moved.predicted()[1], centres[2]) << "six cells off";
            EXPECT_FALSE(moved.wants(osg::Vec2i(10, 0)));

            CellTarget between = targetAt(osg::Vec2i(20, 0));
            between.predict(std::array{ centres[0], centres[1] });
            EXPECT_EQ(between.predicted()[0], centres[0]) << "as near as the other, and the earlier";
            between.predict(std::array{ centres[1] });
            EXPECT_EQ(between.predicted().size(), 1u);
            EXPECT_EQ(between, [&] {
                CellTarget same = targetAt(osg::Vec2i(20, 0));
                same.predict(std::array{ centres[1] });
                return same;
            }()) << "a centre dropped leaves nothing behind it";
        }

        /// When a reader's thread runs beside a settled walk, which is the system's to say: every read it may take
        /// as soon as it may, none but the one the frame waits for, or a read picked on one frame and filed on the
        /// next, in hand across whatever the frame did between.
        enum class ReaderRuns
        {
            Ahead,
            WhenWaitedFor,
            HeldInHand,
        };

        /// **A settled walk over `targets`, a frame each**, beside a reader that runs as `runs` says: the cell each
        /// frame adopted, or nothing. A frame retargets where its target moved, waits for the read it is owed as
        /// `CellSupply::awaitOwed` does, counts what was filed and adopts one cell.
        std::vector<std::optional<osg::Vec2i>> adoptedOver(
            const std::span<const CellTarget> targets, const ReaderRuns runs)
        {
            CellTable table;
            CellReturns back;
            CellsDropped dropped;
            std::deque<PreparedCell> made;
            std::optional<CellPick> inHand;
            const auto file = [&](const CellPick& pick) {
                PreparedCell& read = made.emplace_back();
                read.mCell = pick.mCell;
                std::ignore = table.file(pick, read);
            };
            const auto readOne = [&] {
                const std::optional<CellPick> pick = table.pick();
                if (pick.has_value())
                    file(*pick);
                return pick.has_value();
            };

            std::vector<std::optional<osg::Vec2i>> adopted;
            std::vector<PreparedCell*> cells;
            std::vector<PreparedGrass*> grass;
            std::optional<CellTarget> asked;
            for (const CellTarget& target : targets)
            {
                if (asked != target)
                    table.retarget(target, back, dropped);
                asked = target;

                if (inHand.has_value())
                    file(*std::exchange(inHand, std::nullopt));
                if (const std::optional<std::size_t> owed = table.findOwed(ReadKind::Cell))
                    while (!table.isRead(*owed, ReadKind::Cell))
                        if (!readOne())
                        {
                            ADD_FAILURE() << "a walk waits for a read the reader may not take";
                            return adopted;
                        }

                table.collectFiled(cells, grass);
                const PreparedCell* const cell = table.adoptCell();
                adopted.push_back(cell != nullptr ? std::optional(cell->mCell) : std::nullopt);

                if (runs == ReaderRuns::Ahead)
                    while (readOne())
                    {
                    }
                if (runs == ReaderRuns::HeldInHand)
                    inHand = table.pick();
            }
            return adopted;
        }

        /// **Which cell a settled frame adopts is the targets' answer and never the reader's clock**: one walk beside
        /// a reader that reads ahead, one that reads only what is waited for, and one that holds a read in hand
        /// across a frame adopt the same cell on every frame. With no prediction and the eye still, the band's nine,
        /// nearest first. With a predicted centre, its nine after the eye's, where a walk that waited for the eye's
        /// band alone adopted them on whichever frames the reader had them by. And across a band's move, where a
        /// read the old band wanted and the new one only keeps was adopted if the reader had filed it by the move and
        /// withdrawn if not: no read is one a band does not want, so it goes back either way.
        TEST(RtxCellTableSettledTest, theCellAFrameAdoptsIsNotTheReadersTiming)
        {
            const auto cellsOnly = [](const osg::Vec2i& cell) {
                CellTarget target = targetAt(cell);
                target.mGrassBand = 0.0f;
                target.mGrassKept = 0.0f;
                return target;
            };
            const auto each = [](const std::vector<std::optional<osg::Vec2i>>& adopted) {
                std::vector<osg::Vec2i> cells;
                for (const std::optional<osg::Vec2i>& cell : adopted)
                    if (cell.has_value())
                        cells.push_back(*cell);
                return cells;
            };

            const std::vector<CellTarget> still(12, cellsOnly(osg::Vec2i(0, 0)));

            CellTarget predicting = cellsOnly(osg::Vec2i(0, 0));
            predicting.predict(std::array{ targetAt(osg::Vec2i(10, 0)).mEye });
            const std::vector<CellTarget> predicted(20, predicting);

            // Three frames at the origin, then two cells east: (1, y) is in both bands, (0, y) only kept by the new
            // one at a cell and a half, and (-1, y) past what it keeps.
            std::vector<CellTarget> moved(3, cellsOnly(osg::Vec2i(0, 0)));
            moved.insert(moved.end(), 12, cellsOnly(osg::Vec2i(2, 0)));
            // And a prediction that comes and goes while the eye walks on.
            std::vector<CellTarget> passing = moved;
            for (std::size_t frame = 2; frame < 6; ++frame)
                passing[frame].predict(std::array{ targetAt(osg::Vec2i(10, 0)).mEye });

            const std::vector<osg::Vec2i> eyes(sNearestFirst.begin(), sNearestFirst.end());
            std::vector<osg::Vec2i> both = eyes;
            for (const osg::Vec2i& cell : sNearestFirst)
                both.push_back(cell + osg::Vec2i(10, 0));
            // The first three of the old band, then the new band's nine less (1, 0), which the old band's third
            // frame had not reached: its own cell, its sides, its corners.
            const std::vector<osg::Vec2i> walked{ osg::Vec2i(0, 0), osg::Vec2i(-1, 0), osg::Vec2i(0, -1),
                osg::Vec2i(2, 0), osg::Vec2i(1, 0), osg::Vec2i(2, -1), osg::Vec2i(2, 1), osg::Vec2i(3, 0),
                osg::Vec2i(1, -1), osg::Vec2i(1, 1), osg::Vec2i(3, -1), osg::Vec2i(3, 1) };

            const std::array<std::pair<const std::vector<CellTarget>*, const std::vector<osg::Vec2i>*>, 3> exact{
                std::pair{ &still, &eyes }, std::pair{ &predicted, &both }, std::pair{ &moved, &walked }
            };
            for (const auto& [targets, expected] : exact)
            {
                SCOPED_TRACE(targets->size());
                const std::vector<std::optional<osg::Vec2i>> waitedFor
                    = adoptedOver(*targets, ReaderRuns::WhenWaitedFor);
                EXPECT_EQ(each(waitedFor), *expected);
                EXPECT_EQ(adoptedOver(*targets, ReaderRuns::Ahead), waitedFor);
                EXPECT_EQ(adoptedOver(*targets, ReaderRuns::HeldInHand), waitedFor);
            }

            const std::vector<std::optional<osg::Vec2i>> waitedFor = adoptedOver(passing, ReaderRuns::WhenWaitedFor);
            EXPECT_EQ(adoptedOver(passing, ReaderRuns::Ahead), waitedFor);
            EXPECT_EQ(adoptedOver(passing, ReaderRuns::HeldInHand), waitedFor);
        }

        /// **A settled walk is owed the nearest read its bands lack**: nothing once the band stands.
        TEST_F(RtxCellTableTest, aSettledWalkIsOwedTheNearestReadItsBandLacks)
        {
            mTable.retarget(targetAt(osg::Vec2i(0, 0)), mBack, mDropped);
            ASSERT_TRUE(mTable.pick().has_value()) << "the groundcover";
            const std::optional<std::size_t> owed = mTable.findOwed(ReadKind::Cell);
            ASSERT_EQ(owed, std::optional<std::size_t>(0));
            EXPECT_FALSE(mTable.isRead(*owed, ReadKind::Cell));
            EXPECT_EQ(readNextCell(), osg::Vec2i(0, 0));
            EXPECT_TRUE(mTable.isRead(*owed, ReadKind::Cell));
            EXPECT_FALSE(mTable.isRead(0, ReadKind::Grass)) << "the groundcover is in hand";

            // Each adopted as it is read, so the reader never waits at the bound.
            std::vector<PreparedCell*> cells;
            std::vector<PreparedGrass*> grasses;
            for (std::size_t at = 0; at < sNearestFirst.size(); ++at)
            {
                if (at > 0)
                    EXPECT_EQ(readNextCell(), sNearestFirst[at]);
                mTable.collectFiled(cells, grasses);
                EXPECT_NE(mTable.adoptCell(), nullptr);
            }
            EXPECT_EQ(mTable.countStood(ReadKind::Cell), 9u);
            EXPECT_FALSE(mTable.findOwed(ReadKind::Cell).has_value()) << "the band stands whole";
            EXPECT_EQ(mTable.findOwed(ReadKind::Grass), std::optional<std::size_t>(0)) << "its groundcover in hand";
        }
    }
}
