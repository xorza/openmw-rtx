#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

#include <components/rtx/common/align.hpp>

namespace Rtx
{
    namespace
    {
        /// Nought and a multiple stand, and what lies a unit to either side of one goes to the next: 255 to 256, 256
        /// to itself, 257 to 512. An alignment that is no power of two divides as any other, 97 by 48 to 144, and one
        /// of one changes nothing.
        TEST(RtxAlignTest, aValueGoesUpToTheNextMultiple)
        {
            EXPECT_EQ(alignUp(0, 256), 0u);
            EXPECT_EQ(alignUp(255, 256), 256u);
            EXPECT_EQ(alignUp(256, 256), 256u);
            EXPECT_EQ(alignUp(257, 256), 512u);
            EXPECT_EQ(alignUp(97, 48), 144u);
            EXPECT_EQ(alignUp(7, 1), 7u);
            constexpr std::uint64_t past = std::uint64_t{ std::numeric_limits<std::uint32_t>::max() } + 2;
            EXPECT_EQ(alignUp(past, 65'536), past + 65'535) << "narrowed to 32 bits";
        }
    }
}
