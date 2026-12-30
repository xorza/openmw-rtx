#include "stats.hpp"

#include <cstdint>

#include <components/misc/framestats.hpp>

namespace Nav {
void reportStats(const Stats& stats, const std::uint32_t frameNumber, Misc::FrameStats& out) {
    out.setAttribute(frameNumber, "NavMesh Waiting", static_cast<double>(stats.mSchedule.mWaiting));
    out.setAttribute(frameNumber, "NavMesh Delayed", static_cast<double>(stats.mSchedule.mDelayed));
    out.setAttribute(frameNumber, "NavMesh Processing", static_cast<double>(stats.mSchedule.mAtWork));
    out.setAttribute(frameNumber, "NavMesh Processed", static_cast<double>(stats.mSchedule.mTaken));

    out.setAttribute(frameNumber, "NavMesh Store Read", static_cast<double>(stats.mStoreReads));
    out.setAttribute(frameNumber, "NavMesh Store Hit", static_cast<double>(stats.mStoreHits));
    out.setAttribute(frameNumber, "NavMesh Store Written", static_cast<double>(stats.mStoreWrites));

    out.setAttribute(frameNumber, "NavMesh CacheSize", static_cast<double>(stats.mCache.mBytes));
    out.setAttribute(frameNumber, "NavMesh CachedTiles", static_cast<double>(stats.mCache.mTiles));
    out.setAttribute(frameNumber, "NavMesh Cache Get", static_cast<double>(stats.mCache.mGetCount));
    out.setAttribute(frameNumber, "NavMesh Cache Hit", static_cast<double>(stats.mCache.mHitCount));

    out.setAttribute(frameNumber, "NavMesh Objects", static_cast<double>(stats.mScene.mObjects));
    out.setAttribute(frameNumber, "NavMesh Heightfields", static_cast<double>(stats.mScene.mLands));
    out.setAttribute(frameNumber, "NavMesh Water", static_cast<double>(stats.mScene.mWaters));
}
} // namespace Nav
