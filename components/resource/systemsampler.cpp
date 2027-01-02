#include "systemsampler.hpp"

#include <algorithm>
#include <utility>

namespace Resource {
SystemSampler::SystemSampler(Sources sources)
    : mSources(std::move(sources)) {}

void SystemSampler::readAvailable() {
    const Result<std::uint64_t, Platform::MemoryUnread> read = mSources.mAvailable();
    if (read.isOk()) {
        mAvailable = read.value();
    } else if (read.error() == Platform::MemoryUnread::Unstated) {
        mAvailable = std::nullopt;
    }
}

void SystemSampler::readHeap(const std::chrono::steady_clock::time_point now) {
    mHeapRead = now;
    const std::optional<Platform::HeapHeld> heap = mSources.mHeap();
    if (!heap.has_value()) {
        mHeapFree = std::nullopt;
        return;
    }
    // A page a trim gave back is free in glibc's report still, and the system's as well.
    const std::uint64_t kept = std::min(heap->mTaken, mSources.mAnonymous().value_or(heap->mTaken));
    mHeapFree = kept - std::min(kept, heap->mInUse);
}

SystemReading SystemSampler::sample(const std::chrono::steady_clock::time_point now, const CacheFlows& flows) {
    const std::optional<std::uint64_t> before = mAvailable;
    readAvailable();

    if (!mHeapRead.has_value() || now - *mHeapRead >= sHeapPeriod) {
        readHeap(now);
    } else if (mHeapFree.has_value()) {
        const std::uint64_t rose
            = mAvailable.has_value() && before.has_value() && *mAvailable > *before ? *mAvailable - *before : 0;
        const std::uint64_t grown = *mHeapFree + flows.mDestroyedBytes - std::min(flows.mDestroyedBytes, rose);
        mHeapFree = grown - std::min(grown, flows.mInsertedBytes);
    }

    const bool isShort = mAvailable.has_value() && *mAvailable < CacheBudget::sReserveBytes;
    if (isShort && mHeapFree.value_or(0) >= mHeapStays + sTrimLeastBytes) {
        mSources.mTrim();
        readAvailable();
        readHeap(now);
        mHeapStays = mHeapFree.value_or(0);
    }
    mHeapStays = std::min(mHeapStays, mHeapFree.value_or(0));

    return SystemReading{ .mAvailable = mAvailable, .mHeapFree = mHeapFree.value_or(0), .mAt = now };
}
} // namespace Resource
