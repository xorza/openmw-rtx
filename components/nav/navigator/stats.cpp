#include "stats.hpp"

#include <cstdint>

#include <components/debug/framestats.hpp>

namespace Nav {
void reportStats(const Stats& stats, const std::uint32_t frameNumber, Debug::FrameStats& out) {
    out.setAttribute(frameNumber, "NavMesh Waiting", static_cast<double>(stats.mSchedule.mWaiting));
    out.setAttribute(frameNumber, "NavMesh Delayed", static_cast<double>(stats.mSchedule.mDelayed));
    out.setAttribute(frameNumber, "NavMesh Processing", static_cast<double>(stats.mSchedule.mAtWork));
    out.setAttribute(frameNumber, "NavMesh Processed", static_cast<double>(stats.mSchedule.mTaken));

    out.setAttribute(frameNumber, "NavMesh Tiles Asked", static_cast<double>(stats.mTiles.mAsked));
    out.setAttribute(frameNumber, "NavMesh Tiles Found", static_cast<double>(stats.mTiles.mFound));
    out.setAttribute(frameNumber, "NavMesh Tiles Built", static_cast<double>(stats.mTiles.mBuilt));

    out.setAttribute(frameNumber, "NavMesh Packs Count", static_cast<double>(stats.mTiles.mPacks.mSize));
    out.setAttribute(frameNumber, "NavMesh Packs Loaded", static_cast<double>(stats.mTiles.mPacks.mLoaded));
    out.setAttribute(frameNumber, "NavMesh Packs Reloaded", static_cast<double>(stats.mTiles.mPacks.mReloaded));
    out.setAttribute(frameNumber, "NavMesh Packs Bytes", static_cast<double>(stats.mTiles.mPacks.mBytes));

    out.setAttribute(frameNumber, "NavMesh Objects", static_cast<double>(stats.mScene.mObjects));
    out.setAttribute(frameNumber, "NavMesh Heightfields", static_cast<double>(stats.mScene.mLands));
    out.setAttribute(frameNumber, "NavMesh Water", static_cast<double>(stats.mScene.mWaters));
}
} // namespace Nav
