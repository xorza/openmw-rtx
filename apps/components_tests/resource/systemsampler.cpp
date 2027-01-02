#include <chrono>
#include <cstdint>
#include <optional>
#include <tuple>

#include <gtest/gtest.h>

#include <components/common/language/result.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/memory.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/systemsampler.hpp>

namespace Resource {
namespace {
constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;

/// A system a test states, and how often its heap was asked.
struct StatedSystem {
    Result<std::uint64_t, Platform::MemoryUnread> mAvailable{ std::uint64_t{ 0 } };
    std::optional<Platform::HeapHeld> mHeap;
    std::uint32_t mHeapAsked = 0;
    std::optional<std::uint64_t> mAnonymous;
    std::uint32_t mTrims = 0;

    /// What the next trim gives back to the system.
    std::uint64_t mGives = 0;

    SystemSampler::Sources sources() {
        return SystemSampler::Sources{ .mAvailable = [this] { return mAvailable; },
            .mHeap =
                [this] {
                    ++mHeapAsked;
                    return mHeap;
                },
            .mAnonymous = [this] { return mAnonymous; },
            .mTrim =
                [this] {
                    ++mTrims;
                    *mAnonymous -= mGives;
                    mAvailable = mAvailable.value() + mGives;
                } };
    }
};

std::chrono::steady_clock::time_point at(const std::chrono::seconds seconds) {
    return std::chrono::steady_clock::time_point(seconds);
}

/// **The budget stands level across an eviction between two reads of the heap**: 8000 MiB left, 2000 held
/// and 500 free on the heap derive one budget. 300 evicted and destroyed into the heap's arenas, the
/// system's figure where it was, are 1700 held and 800 free; 300 the allocator gave back to the system are
/// 8300 left and 500 free; and 200 taken in from the heap's free memory are 2200 held and 300 free: the
/// same budget each time, where a heap figure read half a minute ago left it 300 short after each eviction.
/// The heap is read at the first sample and again half a minute on, which replaces what was carried.
TEST(ResourceSystemSamplerTest, theBudgetStandsLevelAcrossAnEvictionBetweenTwoReadsOfTheHeap) {
    using namespace std::chrono_literals;
    StatedSystem system;
    system.mAvailable = 8000 * sMiB;
    system.mHeap = Platform::HeapHeld{ .mTaken = 3000 * sMiB, .mInUse = 2500 * sMiB, .mArenas = {} };
    SystemSampler sampler(system.sources());
    const auto budgetOf = [](const SystemReading& reading, const std::uint64_t held) {
        return CacheBudget::derive(reading.mAvailable, held, reading.mHeapFree);
    };

    const SystemReading first = sampler.sample(at(0s), CacheFlows{});
    EXPECT_EQ(first.mAvailable, std::optional<std::uint64_t>(8000 * sMiB));
    EXPECT_EQ(first.mHeapFree, 500 * sMiB);
    EXPECT_EQ(first.mAt, at(0s));
    const std::uint64_t budget = budgetOf(first, 2000 * sMiB);
    ASSERT_EQ(budget, 10500 * sMiB - CacheBudget::sReserveBytes);

    const SystemReading intoTheHeap
        = sampler.sample(at(1s), CacheFlows{ .mDestroyedBytes = 300 * sMiB, .mInsertedBytes = 0 });
    EXPECT_EQ(intoTheHeap.mHeapFree, 800 * sMiB);
    EXPECT_EQ(budgetOf(intoTheHeap, 1700 * sMiB), budget);

    system.mAvailable = 8300 * sMiB;
    const SystemReading backToTheSystem
        = sampler.sample(at(2s), CacheFlows{ .mDestroyedBytes = 300 * sMiB, .mInsertedBytes = 0 });
    EXPECT_EQ(backToTheSystem.mHeapFree, 800 * sMiB) << "what the system's figure rose by is the system's";
    EXPECT_EQ(budgetOf(backToTheSystem, 1400 * sMiB), budget);

    const SystemReading takenIn
        = sampler.sample(at(3s), CacheFlows{ .mDestroyedBytes = 0, .mInsertedBytes = 200 * sMiB });
    EXPECT_EQ(takenIn.mHeapFree, 600 * sMiB);
    EXPECT_EQ(budgetOf(takenIn, 1600 * sMiB), budget);

    // **Never under nought, and half of a rise is half the system's**: 100 destroyed while the system's figure
    // rose by 40 leaves 60 with the heap, 660, and 5000 taken in leaves none.
    system.mAvailable = 8340 * sMiB;
    EXPECT_EQ(
        sampler.sample(at(4s), CacheFlows{ .mDestroyedBytes = 100 * sMiB, .mInsertedBytes = 0 }).mHeapFree, 660 * sMiB
    );
    EXPECT_EQ(sampler.sample(at(5s), CacheFlows{ .mDestroyedBytes = 0, .mInsertedBytes = 5000 * sMiB }).mHeapFree, 0u);
    EXPECT_EQ(system.mHeapAsked, 1u) << "the heap read once in its period";

    static_assert(SystemSampler::sHeapPeriod == 30s);
    EXPECT_EQ(sampler.sample(at(29s), CacheFlows{}).mHeapFree, 0u);
    EXPECT_EQ(system.mHeapAsked, 1u);
    system.mHeap = Platform::HeapHeld{ .mTaken = 3000 * sMiB, .mInUse = 2900 * sMiB, .mArenas = {} };
    EXPECT_EQ(
        sampler.sample(at(30s), CacheFlows{ .mDestroyedBytes = 70 * sMiB, .mInsertedBytes = 0 }).mHeapFree, 100 * sMiB
    ) << "a read replaces what was carried, the flows before it in it already";
    EXPECT_EQ(system.mHeapAsked, 2u);
}

/// **A read that failed leaves the last figure standing, and a system that states nothing leaves none**: 6000
/// MiB read, then a failure, is 6000 still, where taken for a system with no figure it unbounded every
/// budget for the tick; a system that states none is none, and a failure after it none still. **A heap
/// whose allocator says nothing is carried as nothing**, whatever the caches destroy.
TEST(ResourceSystemSamplerTest, aReadThatFailedLeavesTheLastFigureStanding) {
    using namespace std::chrono_literals;
    StatedSystem system;
    system.mAvailable = 6000 * sMiB;
    SystemSampler sampler(system.sources());
    EXPECT_EQ(sampler.sample(at(0s), CacheFlows{}).mAvailable, std::optional<std::uint64_t>(6000 * sMiB));
    system.mAvailable = Err{ Platform::MemoryUnread::Failed };
    const SystemReading failed
        = sampler.sample(at(1s), CacheFlows{ .mDestroyedBytes = 90 * sMiB, .mInsertedBytes = 0 });
    EXPECT_EQ(failed.mAvailable, std::optional<std::uint64_t>(6000 * sMiB));
    EXPECT_EQ(failed.mHeapFree, 0u) << "no heap figure to carry";
    EXPECT_NE(CacheBudget::derive(failed.mAvailable, 0, failed.mHeapFree), CacheBudget::sUnbounded);

    system.mAvailable = Err{ Platform::MemoryUnread::Unstated };
    EXPECT_EQ(sampler.sample(at(2s), CacheFlows{}).mAvailable, std::nullopt);
    system.mAvailable = Err{ Platform::MemoryUnread::Failed };
    EXPECT_EQ(sampler.sample(at(3s), CacheFlows{}).mAvailable, std::nullopt);
}

/// **The heap gives back what it holds free where the system has less than the reserve left**, and only what it freed
/// since is worth another trim. 1024 MiB left is the reserve whole, and trims nothing. 1023 left, 3000 taken and 2000
/// in use are 1000 free: a trim gives back 900, and glibc reports the pages as free still, so the 2100 the process
/// holds leave 100 free beside 1923 left, the same 2023 as before. 355 free are 255 more than that trim left, and 356
/// are another.
TEST(ResourceSystemSamplerTest, theHeapGivesBackWhatItHoldsFreeWhereTheSystemRunsShort) {
    using namespace std::chrono_literals;
    StatedSystem system;
    system.mAvailable = 1024 * sMiB;
    system.mHeap = Platform::HeapHeld{ .mTaken = 3000 * sMiB, .mInUse = 2000 * sMiB, .mArenas = {} };
    system.mAnonymous = 3000 * sMiB;
    system.mGives = 900 * sMiB;
    SystemSampler sampler(system.sources());
    EXPECT_EQ(sampler.sample(at(0s), CacheFlows{}).mHeapFree, 1000 * sMiB);
    EXPECT_EQ(system.mTrims, 0u);

    system.mAvailable = 1023 * sMiB;
    const SystemReading trimmed = sampler.sample(at(1s), CacheFlows{});
    EXPECT_EQ(system.mTrims, 1u);
    EXPECT_EQ(trimmed.mAvailable, std::optional<std::uint64_t>(1923 * sMiB));
    EXPECT_EQ(trimmed.mHeapFree, 100 * sMiB);

    static_assert(SystemSampler::sTrimLeastBytes == 256 * sMiB);
    system.mGives = 0;
    system.mAvailable = 500 * sMiB;
    const auto destroyed = [](const std::uint64_t mebibytes) {
        return CacheFlows{ .mDestroyedBytes = mebibytes * sMiB, .mInsertedBytes = 0 };
    };
    EXPECT_EQ(sampler.sample(at(2s), destroyed(255)).mHeapFree, 355 * sMiB);
    EXPECT_EQ(system.mTrims, 1u);
    std::ignore = sampler.sample(at(3s), destroyed(1));
    EXPECT_EQ(system.mTrims, 2u);
}
} // namespace
} // namespace Resource
