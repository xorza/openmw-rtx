#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

#include <components/misc/result.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/memory.hpp>

#include "cachebudget.hpp"

namespace Resource
{
    /// One reading of the system's memory: what it leaves the process, nothing where it states none, and what the
    /// process's heap took and holds free, which is the process's own to take again.
    struct SystemReading
    {
        std::optional<std::uint64_t> mAvailable;
        std::uint64_t mHeapFree = 0;
        std::chrono::steady_clock::time_point mAt;
    };

    /// **What the arbiter derives from** (`MemoryArbiter`): the system's figure, read at every sample, and the heap's
    /// free memory, read every `sHeapPeriod` and carried between its reads by the caches' own flows. Carried, since
    /// what an eviction frees into the heap's arenas is in no other term: the caches hold it no more, the system
    /// was never given it, and a heap figure half a minute old leaves it out, so the budget fell by every eviction
    /// and the next tick evicted for it again, until the next read of the heap gave it all back at once.
    class SystemSampler
    {
    public:
        /// **How often the heap is read**: glibc's report walks every arena under its locks, which every thread
        /// that allocates meanwhile waits on, and a read of the system with it took up to 11 ms on the handheld's
        /// Repack heap, a hitch a second where a frame allocates (`research/2026-11-20-heap-report-read-time.md`).
        static constexpr std::chrono::seconds sHeapPeriod{ 30 };

        /// Where the two figures are read: the system's (`Platform::availableMemory`, `Platform::heapHeld`), or a
        /// test's.
        struct Sources
        {
            std::function<Result<std::uint64_t, Platform::MemoryUnread>()> mAvailable;
            std::function<std::optional<Platform::HeapHeld>()> mHeap;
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
        SystemReading sample(std::chrono::steady_clock::time_point now, const CacheFlows& flows);

    private:
        Sources mSources;
        std::optional<std::uint64_t> mAvailable;

        /// The heap's free memory as last read and carried since, nothing where its allocator says none.
        std::optional<std::uint64_t> mHeapFree;
        std::optional<std::chrono::steady_clock::time_point> mHeapRead;
    };
}
