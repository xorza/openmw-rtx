
#include <gtest/gtest.h>

#include <components/esm/refid.hpp>
#include <components/rtx/mirror/cells/read/cellworld.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// **A world made again names what moved**: nothing for one world, and each field that moved in its order,
        /// the worldspace and the mask here.
        TEST(RtxCellWorldTest, aChangeNamesWhatMoved)
        {
            CellWorld from;
            EXPECT_EQ(describeChange(from, from), "");
            CellWorld to = from;
            to.mWorldspace = ESM::RefId::stringRefId("sys::default");
            to.mMask = 1u;
            EXPECT_EQ(describeChange(from, to), "the worldspace, the mask");
        }
    }
}
