#pragma once

#include <cstddef>
#include <cstdint>

#include <components/nav/scene/scenestats.hpp>
#include <components/nav/store/navmeshtilescachestats.hpp>

#include "tileschedule.hpp"

namespace Misc {
class FrameStats;
}

namespace Nav {
struct Stats {
    SceneStats mScene;
    TileScheduleStats mSchedule;
    NavMeshTilesCacheStats mCache;

    /// Tiles asked of the store, those it had, and those built and handed to it to write.
    std::size_t mStoreReads = 0;
    std::size_t mStoreHits = 0;
    std::size_t mStoreWrites = 0;
};

void reportStats(const Stats& stats, std::uint32_t frameNumber, Misc::FrameStats& out);
} // namespace Nav
