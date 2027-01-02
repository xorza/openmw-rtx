#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

#include <components/common/language/result.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/memory.hpp>

#include "cachebudget.hpp"

namespace Resource {
/// One reading of the system's memory: what it leaves the process, nothing where it states none, and what the
/// process's heap took and holds free, which is the process's own to take again.
struct SystemReading {
    std::optional<std::uint64_t> mAvailable;
    std::uint64_t mHeapFree = 0;
    std::chrono::steady_clock::time_point mAt;
};

/// **What the arbiter derives from** (`MemoryArbiter`): the system's figure, read at every sample, and the heap's
/// free memory, read every `sHeapPeriod` and carried between its reads by the caches' own flows. Carried, since
/// what an eviction frees into the heap's arenas is in no other term: the caches hold it no more, the system
/// was never given it, and a heap figure half a minute old leaves it out, so the budget fell by every eviction
/// and the next tick evicted for it again, until the next read of the heap gave it all back at once.
class SystemSampler {
public:
    /// **How often the heap is read**: glibc's report walks every arena under its locks, which every thread
    /// that allocates meanwhile waits on, and a read of the system with it took up to 11 ms on the handheld's
    /// Repack heap, a hitch a second where a frame allocates (`.notes/research/2026-11-20-heap-report-read-time.md`).
    static constexpr std::chrono::seconds sHeapPeriod{ 30 };

    /// **How much the heap has to have freed since its last trim for another**: a trim walks every arena under its
    /// lock, so one that would give little back is not worth its wait, and one that has twice as much to give holds a
    /// frame up twice as long (`.notes/research/2027-01-02-tours-under-memory-limits.md`).
    static constexpr std::uint64_t sTrimLeastBytes = std::uint64_t{ 256 } << 20;

    /// Where the figures are read and the heap is trimmed: the system's (`Platform::availableMemory`,
    /// `Platform::heapHeld`, `Platform::trimHeap`), or a test's.
    struct Sources {
        std::function<Result<std::uint64_t, Platform::MemoryUnread>()> mAvailable;
        std::function<std::optional<Platform::HeapHeld>()> mHeap;

        /// The process's anonymous memory, swapped out or not, which a page the heap gave back is no part of.
        std::function<std::optional<std::uint64_t>()> mAnonymous;
        std::function<void()> mTrim;
    };

    explicit SystemSampler(Sources sources);

    /// One reading at `now`, `flows` being what the caches destroyed and took in since the last.
    ///
    /// **A read of the system that failed leaves its last figure standing**, and one that states nothing leaves
    /// none. **Between two reads of the heap its free memory rises by what the caches destroyed, less what the
    /// system's figure rose by, and falls by what they took in, never under nought**: a block the allocator
    /// gave back to the system is in the system's figure, and what a load took it took from the heap's free
    /// memory first. Both lean low, where a figure too high is memory the caches keep that nothing has. A heap
    /// whose allocator says nothing is carried as nothing.
    ///
    /// **Short of the reserve, the heap gives back what it holds free** (`CacheBudget::sReserveBytes`): an arena's free
    /// memory serves that arena alone, so another that grows takes the system's last while a gigabyte stands free, and
    /// the system ends the process. systemd's answer to memory pressure is the same (https://systemd.io/PRESSURE/).
    SystemReading sample(std::chrono::steady_clock::time_point now, const CacheFlows& flows);

private:
    void readAvailable();
    void readHeap(std::chrono::steady_clock::time_point now);

    Sources mSources;
    std::optional<std::uint64_t> mAvailable;

    /// The heap's free memory as last read and carried since, nothing where its allocator says none.
    std::optional<std::uint64_t> mHeapFree;
    std::optional<std::chrono::steady_clock::time_point> mHeapRead;

    /// The least the heap held free since its last trim, which that trim could not give back.
    std::uint64_t mHeapStays = 0;
};
} // namespace Resource
