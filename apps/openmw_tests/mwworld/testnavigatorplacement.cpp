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
        /// made with.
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
        }
    }
}
