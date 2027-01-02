#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/language/result.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/memory.hpp>
#include <components/resource/budgetedobjectcache.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/resource/systemsampler.hpp>
#include <components/resource/systemshare.hpp>
#include <components/testing/figureof.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

namespace Resource {
namespace {
constexpr std::uint64_t sGiB = std::uint64_t{ 1 } << 30;

SystemReading readingAt(const std::optional<std::uint64_t> available, const std::chrono::seconds at) {
    return SystemReading{
        .mAvailable = available, .mHeapFree = sGiB / 2, .mAt = std::chrono::steady_clock::time_point(at)
    };
}

/// A system that leaves `available` and whose heap holds half a gigabyte free.
SystemSampler::Sources systemOf(const Result<std::uint64_t, Platform::MemoryUnread>& available) {
    return SystemSampler::Sources{ .mAvailable = [available] { return available; },
        .mHeap =
            [] {
                return std::optional(
                    Platform::HeapHeld{ .mTaken = 2 * sGiB, .mInUse = 2 * sGiB - sGiB / 2, .mArenas = {} }
                );
            },
        .mAnonymous = [] { return std::optional<std::uint64_t>(); },
        .mTrim = [] {} };
}

/// **A tick derives the caches' budget and the device's bound from one reading**: 6 GiB left with half a
/// gigabyte free on the heap, nothing held, is 5.5 GiB less the reserve's one; a device that posted 2 GiB is
/// held to its own and the 6 left, less the host's half, 7.5. With no device the bound is nothing, and a system
/// that states nothing leaves the caches unbounded.
TEST(ResourceMemoryArbiterTest, aTickDerivesTheCachesBudgetAndTheDevicesBoundFromOneReading) {
    Vitals::Board board{ std::span<std::byte>() };
    CacheBudget budget(0);
    MemoryArbiter arbiter(board, budget, systemOf(6 * sGiB));
    arbiter.tick(std::chrono::steady_clock::time_point{});
    EXPECT_EQ(budget.getBytes(), 6 * sGiB + sGiB / 2 - CacheBudget::sReserveBytes);
    EXPECT_EQ(arbiter.getDeviceBound(), std::nullopt) << "no device posted";
    EXPECT_EQ(arbiter.getAvailable(), std::optional<std::uint64_t>(6 * sGiB));

    arbiter.postDeviceHeld(2 * sGiB);
    arbiter.take(readingAt(6 * sGiB, std::chrono::seconds(1)));
    EXPECT_EQ(arbiter.getDeviceBound(), std::optional<std::uint64_t>(SystemShare::boundOf(2 * sGiB, 6 * sGiB)));
    EXPECT_EQ(*arbiter.getDeviceBound(), 8 * sGiB - SystemShare::sHostReserveBytes);

    arbiter.take(readingAt(std::nullopt, std::chrono::seconds(2)));
    EXPECT_EQ(budget.getBytes(), CacheBudget::sUnbounded);
    // How long each read took is kept, the slowest since the last ask: a read held for 3 ms is at least that.
    Vitals::Board slowBoard{ std::span<std::byte>() };
    CacheBudget slowBudget(0);
    MemoryArbiter slow(
        slowBoard, slowBudget,
        SystemSampler::Sources{ .mAvailable = []() -> Result<std::uint64_t, Platform::MemoryUnread> {
                                   const std::chrono::steady_clock::time_point until
                                       = std::chrono::steady_clock::now() + std::chrono::milliseconds(3);
                                   while (std::chrono::steady_clock::now() < until) {
                                   }
                                   return 6 * sGiB;
                               },
            .mHeap = [] { return std::optional<Platform::HeapHeld>(); },
            .mAnonymous = [] { return std::optional<std::uint64_t>(); },
            .mTrim = [] {} }
    );
    slow.tick(std::chrono::steady_clock::time_point{});
    EXPECT_GE(slow.takeSlowestRead(), std::chrono::milliseconds(3));
    EXPECT_EQ(slow.takeSlowestRead(), std::chrono::nanoseconds{}) << "taken";
}

/// **A tick destroys what the caches evicted before it reads the system**: alive, an evicted value is in no
/// term of the budget. A value of 40 evicted by an insertion past a budget of 60 is gone by the time the
/// reading is taken.
TEST(ResourceMemoryArbiterTest, aTickDestroysTheEvictedBeforeItReads) {
    Vitals::Board board{ std::span<std::byte>() };
    CacheBudget budget(60);
    BudgetedObjectCache<std::int32_t, std::shared_ptr<const std::string>> cache(budget);
    const auto loadOf = [](std::uint64_t bytes) {
        return [bytes] {
            return Loaded<std::shared_ptr<const std::string>>{ .mValue = std::make_shared<const std::string>("loaded"),
                .mBytes = bytes };
        };
    };
    const std::weak_ptr<const std::string> first = cache.getOrLoad(1, loadOf(40));
    cache.getOrLoad(2, loadOf(40));
    ASSERT_FALSE(first.expired()) << "evicted, and alive until a tick";

    bool destroyedFirst = false;
    MemoryArbiter arbiter(
        board, budget,
        SystemSampler::Sources{ .mAvailable = [&]() -> Result<std::uint64_t, Platform::MemoryUnread> {
                                   destroyedFirst = first.expired();
                                   return Err{ Platform::MemoryUnread::Unstated };
                               },
            .mHeap = [] { return std::optional<Platform::HeapHeld>(); },
            .mAnonymous = [] { return std::optional<std::uint64_t>(); },
            .mTrim = [] {} }
    );
    arbiter.tick(std::chrono::steady_clock::time_point{});
    EXPECT_TRUE(destroyedFirst);
}

/// **The memory's figures are the reading's own**, and little is left under a gigabyte for five seconds, next to none
/// under a quarter of one for two. A system that states nothing leaves the figures unset, which no limit judges.
TEST(ResourceMemoryArbiterTest, theMemorysFiguresStandOnTheBoard) {
    Vitals::Board board{ std::span<std::byte>() };
    CacheBudget budget(0);
    MemoryArbiter arbiter(board, budget, systemOf(Err{ Platform::MemoryUnread::Unstated }));
    const auto valueOf = [&](const std::string_view name) { return TestingOpenMW::figureOf(board, name); };
    arbiter.tick(std::chrono::steady_clock::time_point{});
    EXPECT_EQ(valueOf("memory available"), std::nullopt);
    EXPECT_EQ(valueOf("caches' budget"), std::nullopt);
    EXPECT_GT(valueOf("this game"), 0.0);

    budget.add(sGiB / 4);
    arbiter.take(readingAt(3 * sGiB, std::chrono::seconds(1)));
    EXPECT_EQ(valueOf("memory available"), static_cast<double>(3 * sGiB));
    EXPECT_EQ(valueOf("heap free"), 0.5 * static_cast<double>(sGiB));
    EXPECT_EQ(valueOf("caches' budget"), 2.75 * static_cast<double>(sGiB)) << "3 + 1/4 + 1/2 less the reserve";

    const auto start = std::chrono::steady_clock::now();
    std::vector<Vitals::Incident> raised;
    /// The flags raised by `seconds` samples of `available`, a second apart.
    std::int64_t second = 0;
    const auto flagsOf = [&](const std::uint64_t available, const std::int64_t seconds) {
        arbiter.take(readingAt(available, std::chrono::seconds(2)));
        for (std::int64_t at = 0; at < seconds; ++at) {
            board.sample(start + std::chrono::seconds(second++));
        }
        board.takeRaised(raised);
        std::vector<const Vitals::Flag*> flags;
        for (const Vitals::Incident& incident : raised) {
            // One that went on and got worse is told again, and raised no more times.
            if (incident.mTimes > 0) {
                flags.push_back(incident.mFlag);
            }
        }
        return flags;
    };
    using Flags = std::vector<const Vitals::Flag*>;
    EXPECT_EQ(flagsOf(sGiB, 7), Flags{});
    EXPECT_EQ(flagsOf(sGiB - 4096, 5), Flags{});
    EXPECT_EQ(flagsOf(sGiB - 4096, 1), Flags{ &sMemoryLow });
    EXPECT_EQ(flagsOf(sGiB / 4, 3), Flags{});
    EXPECT_EQ(flagsOf(sGiB / 4 - 4096, 2), Flags{});
    EXPECT_EQ(flagsOf(sGiB / 4 - 4096, 1), Flags{ &sMemoryOut });
}

/// Loading again what the budget let go is counted over every cache, and 51 a second for three seconds is a thrash.
TEST(ResourceMemoryArbiterTest, loadingAgainWhatTheBudgetLetGoIsAThrash) {
    Vitals::Board board{ std::span<std::byte>() };
    CacheBudget budget(2);
    BudgetedObjectCache<std::int32_t, std::shared_ptr<const std::string>> cache(budget);
    MemoryArbiter arbiter(board, budget, systemOf(sGiB / 2));
    const auto start = std::chrono::steady_clock::now();
    std::vector<Vitals::Incident> raised;
    const auto loadedAgain = [&](const std::int64_t second, const std::int32_t count) {
        budget.setBytes(2);
        // Three in turn where two fit: each is let go of before its turn comes again.
        for (std::int32_t at = 0; at < count; ++at) {
            cache.getOrLoad(second * 3 + at % 3, [] {
                return Loaded<std::shared_ptr<const std::string>>{
                    .mValue = std::make_shared<const std::string>("loaded"), .mBytes = 1
                };
            });
        }
        arbiter.tick(std::chrono::steady_clock::time_point(std::chrono::seconds(second)));
        board.sample(start + std::chrono::seconds(second));
        board.takeRaised(raised);
        return std::ranges::find(raised, &sCacheThrash, &Vitals::Incident::mFlag) != raised.end();
    };
    // The first three of each second are new.
    EXPECT_FALSE(loadedAgain(0, 3));
    for (const std::int64_t second : { 1, 2, 3, 4, 5 }) {
        EXPECT_FALSE(loadedAgain(second, 53)) << "50 a second";
    }
    for (const std::int64_t second : { 6, 7, 8 }) {
        EXPECT_FALSE(loadedAgain(second, 54)) << second;
    }
    EXPECT_TRUE(loadedAgain(9, 54));
}

/// **A claim the device makes ends as ticks go by, whatever arrives**: a device that held 4 GiB and gives 2
/// back claims what its average stands above what it holds, which the caches leave it; half an hour of ticks
/// with nothing else posted brings the average down to its 2, the claim `2 GiB × e^(-1800 / 60)` under a byte,
/// where a claim read only as content arrived stood withheld from the caches for good.
TEST(ResourceMemoryArbiterTest, aClaimTheDeviceMakesEndsAsTicksGoBy) {
    Vitals::Board board{ std::span<std::byte>() };
    CacheBudget budget(0);
    MemoryArbiter arbiter(board, budget, systemOf(8 * sGiB));
    arbiter.postDeviceHeld(4 * sGiB);
    arbiter.take(readingAt(8 * sGiB, std::chrono::seconds(0)));
    const std::uint64_t free = 8 * sGiB + sGiB / 2 - CacheBudget::sReserveBytes;
    EXPECT_EQ(budget.getBytes(), free) << "no claim on the first reading";

    arbiter.postDeviceHeld(2 * sGiB);
    arbiter.take(readingAt(10 * sGiB, std::chrono::seconds(1)));
    const std::uint64_t claimed = 10 * sGiB + sGiB / 2 - CacheBudget::sReserveBytes - budget.getBytes();
    EXPECT_GT(claimed, 0u) << "a block given back is claimed";

    for (std::int64_t second = 2; second <= 1800; ++second) {
        arbiter.take(readingAt(10 * sGiB, std::chrono::seconds(second)));
    }
    EXPECT_EQ(budget.getBytes(), 10 * sGiB + sGiB / 2 - CacheBudget::sReserveBytes) << "the claim ended";
}
} // namespace
} // namespace Resource
