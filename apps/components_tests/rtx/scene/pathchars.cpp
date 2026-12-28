#include <cstddef>
#include <string>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/scene/pathchars.hpp>

namespace Rtx
{
    namespace
    {
        /// **A path is kept as a copy that stands where it was laid**, whatever is kept after it: two paths lie end
        /// to end in the first block, eleven characters and then ten, and a third of a whole block, which the first
        /// block has no room left for, takes the second block and moves neither. A path given back gives its room to
        /// the next that fits it, and an empty path takes none.
        TEST(RtxPathCharsTest, aPathKeptStandsWhereItWasLaidUntilItIsGivenBack)
        {
            PathChars chars;
            const std::string first = "textures/a.";
            const PathChars::Kept one = chars.keep(first);
            const PathChars::Kept two = chars.keep("textures/b");
            EXPECT_EQ(one.mPath, "textures/a.");
            EXPECT_NE(one.mPath.data(), first.data()) << "a view of the caller's own characters";
            EXPECT_EQ(one.mRun, (Rtx::Run{ .mOffset = 0, .mCount = 11 }));
            EXPECT_EQ(two.mRun, (Rtx::Run{ .mOffset = 11, .mCount = 10 }));
            EXPECT_EQ(two.mPath.data(), one.mPath.data() + 11);

            const std::string whole(PathChars::sBlock, 'x');
            const PathChars::Kept block = chars.keep(whole);
            EXPECT_EQ(block.mRun, (Rtx::Run{ .mOffset = PathChars::sBlock, .mCount = PathChars::sBlock }));
            EXPECT_EQ(block.mPath, whole);
            EXPECT_EQ(one.mPath, "textures/a.") << "a block made moved a path kept";
            EXPECT_EQ(two.mPath, "textures/b");
            EXPECT_EQ(chars.getUsed(), 21u + PathChars::sBlock);

            chars.release(one.mRun);
            EXPECT_EQ(chars.getUsed(), 10u + PathChars::sBlock);
            const PathChars::Kept third = chars.keep("meshes/c.ni");
            EXPECT_EQ(third.mRun, one.mRun) << "the room given back was passed over";
            EXPECT_EQ(third.mPath.data(), two.mPath.data() - 11);
            EXPECT_EQ(two.mPath, "textures/b") << "a path laid beside another wrote over it";

            // A path given back and kept again from the view of it, as a table does that made its room by letting
            // go of the path's last slot: laid where it stands.
            chars.release(third.mRun);
            const PathChars::Kept again = chars.keep(third.mPath);
            EXPECT_EQ(again.mRun, third.mRun);
            EXPECT_EQ(again.mPath, "meshes/c.ni");

            const PathChars::Kept none = chars.keep("");
            EXPECT_TRUE(none.mPath.empty());
            EXPECT_TRUE(none.mRun.empty());
            chars.release(none.mRun);
            EXPECT_EQ(chars.getUsed(), 21u + PathChars::sBlock);
        }

        /// **A path kept inside the room takes nothing from the heap**: room for a block and a character more is two
        /// blocks made ahead, and a path that lands in the second, past a first one filled whole, finds it there.
        TEST(RtxPathCharsTest, aPathKeptInsideTheRoomTakesNothingFromTheHeap)
        {
            PathChars chars;
            chars.reserve(std::size_t{ PathChars::sBlock } + 1);
            const std::string whole(PathChars::sBlock, 'y');
            PathChars::Kept first;
            PathChars::Kept second;
            EXPECT_EQ(Testing::allocationsIn([&] {
                first = chars.keep(whole);
                second = chars.keep("textures/past_the_first_block.dds");
            }),
                0u);
            EXPECT_EQ(second.mRun.mOffset, PathChars::sBlock);
            EXPECT_EQ(second.mPath, "textures/past_the_first_block.dds");
        }
    }
}
