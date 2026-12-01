#include "systemsampler.hpp"

#include <algorithm>
#include <utility>

namespace Resource
{
    SystemSampler::SystemSampler(Sources sources)
        : mSources(std::move(sources))
    {
    }

    SystemReading SystemSampler::sample(const std::chrono::steady_clock::time_point now, const CacheFlows& flows)
    {
        const Result<std::uint64_t, Platform::MemoryUnread> read = mSources.mAvailable();
        std::optional<std::uint64_t> available = mAvailable;
        if (read.isOk())
            available = read.value();
        else if (read.error() == Platform::MemoryUnread::Unstated)
            available = std::nullopt;

        if (!mHeapRead.has_value() || now - *mHeapRead >= sHeapPeriod)
        {
            const std::optional<Platform::HeapHeld> heap = mSources.mHeap();
            mHeapFree
                = heap.has_value() ? std::optional(heap->mTaken - std::min(heap->mTaken, heap->mInUse)) : std::nullopt;
            mHeapRead = now;
        }
        else if (mHeapFree.has_value())
        {
            const std::uint64_t rose = available.has_value() && mAvailable.has_value() && *available > *mAvailable
                ? *available - *mAvailable
                : 0;
            const std::uint64_t grown = *mHeapFree + flows.mDestroyedBytes - std::min(flows.mDestroyedBytes, rose);
            mHeapFree = grown - std::min(grown, flows.mInsertedBytes);
        }

        mAvailable = available;
        return SystemReading{ .mAvailable = available, .mHeapFree = mHeapFree.value_or(0), .mAt = now };
    }
}
