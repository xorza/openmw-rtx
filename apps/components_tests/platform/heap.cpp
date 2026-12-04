#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include <components/platform/heap.hpp>

namespace Platform
{
    namespace
    {
        /// **A block held is in use, and given back is not**: 64 MiB taken moves what the heap holds in use by those
        /// bytes and up to a page more — the allocator's header and the page it rounds a block of its own to, as
        /// both glibc and Windows give a block this large memory of its own — and given back, to where it stood, each
        /// within what the binary's other threads allocate meanwhile. Each arena keeps no more free than it took, and
        /// all of them took no more than the heap. An allocator that does not report says nothing, as it states.
        TEST(PlatformHeapTest, aBlockHeldIsInUseAndGivenBackIsNot)
        {
            constexpr std::uint64_t sBytes = std::uint64_t{ 64 } << 20;
            constexpr std::uint64_t sPage = 4096;
            // What the binary's other threads may take or give back between two readings, which are of the whole
            // process: a few kilobytes were seen, once in eight runs beside the run record's tests.
            constexpr std::uint64_t sOthers = 64 * 1024;
            const std::optional<HeapHeld> before = heapHeld();
            ASSERT_EQ(before.has_value(), heapReports()) << "an allocator that says other than it states";
            if (!heapReports())
                return;
            {
                std::vector<std::byte> block(sBytes);
                // Written through a volatile view: an allocation nothing observes may be elided, as the standard lets
                // a compiler do with new and delete.
                volatile std::byte* const observed = block.data();
                observed[sBytes - 1] = std::byte{ 1 };
                const std::optional<HeapHeld> during = heapHeld();
                ASSERT_TRUE(during.has_value());
                EXPECT_GE(during->mInUse + sOthers - before->mInUse, sBytes);
                EXPECT_LE(during->mInUse - before->mInUse, sBytes + sPage + sOthers);
                EXPECT_GE(during->mTaken, during->mInUse) << "more in use than taken";
                std::uint64_t arenas = 0;
                for (const HeapArena& arena : during->mArenas)
                {
                    EXPECT_LE(arena.mFree, arena.mTaken) << "an arena with more free than it took";
                    arenas += arena.mTaken;
                }
                EXPECT_LE(arenas, during->mTaken) << "the arenas took more than the heap";
            }
            const std::optional<HeapHeld> after = heapHeld();
            ASSERT_TRUE(after.has_value());
            EXPECT_LE(after->mInUse, before->mInUse + sOthers);
            EXPECT_LE(before->mInUse, after->mInUse + sOthers);
        }

        /// **A block states what the allocator gave it**: no less than was asked, and no more than the allocator's
        /// rounding adds. glibc gives no block under 24 bytes and rounds a larger one up to sixteen with eight of
        /// its header inside, fifteen more at the most, and gives a free chunk whole where what a split would leave
        /// is under its smallest chunk of 32, sixteen more; Windows' heap and a sanitizer's allocator state the
        /// request.
        TEST(PlatformHeapTest, aBlockStatesWhatTheAllocatorGaveIt)
        {
            for (const std::size_t asked : { std::size_t{ 1 }, std::size_t{ 100 }, std::size_t{ 4096 } })
            {
                const std::unique_ptr<std::byte[]> block = std::make_unique_for_overwrite<std::byte[]>(asked);
                const std::size_t given = blockBytes(block.get());
                EXPECT_GE(given, asked) << asked;
                EXPECT_LE(given, std::max(std::size_t{ 24 }, asked + 15) + 16) << asked;
            }
        }
    }
}
