#include <cstddef>

#include <gtest/gtest.h>

#include <apps/openmw/mwworld/cellref.hpp>
#include <apps/openmw/mwworld/navigatorplacement.hpp>
#include <apps/openmw/mwworld/refdata.hpp>
#include <components/detournavigator/objectplacement.hpp>
#include <components/esm/position.hpp>
#include <components/esm3/cellref.hpp>

namespace MWWorld
{
    namespace
    {
        using DetourNavigator::ObjectPlacement;

        ESM::CellRef makeRef(const ESM::RefNum refNum)
        {
            ESM::CellRef ref;
            ref.blank();
            ref.mRefNum = refNum;
            ref.mPos = ESM::Position{ .pos = { 1, 2, 3 }, .rot = { 0.25f, 0.5f, 0.75f } };
            return ref;
        }

        /// A reference a content file made is placed in the pose the file gave it, moved with any one of the pose's
        /// six numbers changed, and placed again once back. One no content file made is moved in the pose it was
        /// made with. The cell reference's own pose and scale are the game's to write as well: a door a Lua script
        /// teleports has its new pose written over both, and a scale lives in the cell reference alone. Either
        /// written is moved, also once written back, and one written what it already held is not.
        TEST(NavigatorPlacementTest, OnlyAContentFilesReferenceInItsOwnPoseIsPlaced)
        {
            const ESM::CellRef fromContent = makeRef(ESM::RefNum{ .mIndex = 0x2a, .mContentFile = 0 });
            const CellRef cellRef(fromContent);
            RefData refData(fromContent);
            EXPECT_EQ(getNavigatorPlacement(cellRef, refData), ObjectPlacement::Placed);

            for (std::size_t i = 0; i < 6; ++i)
            {
                SCOPED_TRACE(i);
                ESM::Position changed = fromContent.mPos;
                (i < 3 ? changed.pos[i] : changed.rot[i - 3]) += 0.5f;
                refData.setPosition(changed);
                EXPECT_EQ(getNavigatorPlacement(cellRef, refData), ObjectPlacement::Moved);
            }

            refData.setPosition(fromContent.mPos);
            EXPECT_EQ(getNavigatorPlacement(cellRef, refData), ObjectPlacement::Placed);

            const ESM::CellRef madeAtRunTime = makeRef(ESM::RefNum{ .mIndex = 0x2a, .mContentFile = -1 });
            EXPECT_EQ(getNavigatorPlacement(CellRef(madeAtRunTime), RefData(madeAtRunTime)), ObjectPlacement::Moved);

            ESM::Position elsewhere = fromContent.mPos;
            elsewhere.pos[0] += 0.5f;

            CellRef teleported(fromContent);
            RefData teleportedData(fromContent);
            teleported.setPosition(fromContent.mPos);
            EXPECT_EQ(getNavigatorPlacement(teleported, teleportedData), ObjectPlacement::Placed);
            teleported.setPosition(elsewhere);
            teleportedData.setPosition(elsewhere);
            EXPECT_EQ(getNavigatorPlacement(teleported, teleportedData), ObjectPlacement::Moved);
            teleported.setPosition(fromContent.mPos);
            teleportedData.setPosition(fromContent.mPos);
            EXPECT_EQ(getNavigatorPlacement(teleported, teleportedData), ObjectPlacement::Moved);

            CellRef scaled(fromContent);
            scaled.setScale(fromContent.mScale);
            EXPECT_EQ(getNavigatorPlacement(scaled, RefData(fromContent)), ObjectPlacement::Placed);
            scaled.setScale(1.5f);
            EXPECT_EQ(getNavigatorPlacement(scaled, RefData(fromContent)), ObjectPlacement::Moved);
            scaled.setScale(fromContent.mScale);
            EXPECT_EQ(getNavigatorPlacement(scaled, RefData(fromContent)), ObjectPlacement::Moved);
        }

        /// A save's reference laid over the content's is placed where it holds the content's pose and scale, and
        /// moved where it holds another of either, though it stands in the pose it holds: the teleported door and
        /// the scaled object a save brings back. Laid over a reference the game had written, or over one that is
        /// not the same reference, as an item dropped in a cell its content file did not put it in, it is moved.
        TEST(NavigatorPlacementTest, ASaveLaidOverTheContentsReferenceIsHeldAgainstIt)
        {
            const ESM::RefNum refNum{ .mIndex = 0x2a, .mContentFile = 0 };
            const ESM::CellRef fromContent = makeRef(refNum);
            const CellRef made(fromContent);
            const auto placementOf = [](const CellRef& over, const ESM::CellRef& saved) {
                return getNavigatorPlacement(CellRef::loadedOver(over, saved), RefData(saved));
            };
            EXPECT_EQ(placementOf(made, fromContent), ObjectPlacement::Placed);

            ESM::CellRef teleported = fromContent;
            teleported.mPos.rot[2] += 0.5f;
            EXPECT_EQ(placementOf(made, teleported), ObjectPlacement::Moved);

            ESM::CellRef scaled = fromContent;
            scaled.mScale = 1.5f;
            EXPECT_EQ(placementOf(made, scaled), ObjectPlacement::Moved);

            CellRef written(fromContent);
            written.setScale(1.5f);
            EXPECT_EQ(placementOf(written, scaled), ObjectPlacement::Moved);

            ESM::CellRef dropped = ESM::makeBlankCellRef();
            EXPECT_EQ(placementOf(CellRef(dropped), dropped), ObjectPlacement::Moved);
            dropped.mRefNum = refNum;
            EXPECT_EQ(placementOf(CellRef(dropped), dropped), ObjectPlacement::Placed);
            EXPECT_EQ(placementOf(CellRef(ESM::makeBlankCellRef()), dropped), ObjectPlacement::Moved);
        }
    }
}
