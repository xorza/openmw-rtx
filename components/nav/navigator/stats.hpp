#pragma once

#include <cstdint>

#include <components/nav/scene/scenestats.hpp>
#include <components/nav/store/tilecachestats.hpp>

#include "tileschedule.hpp"

namespace Debug {
class FrameStats;
}

namespace Nav {
struct Stats {
    SceneStats mScene;
    TileScheduleStats mSchedule;
    TileCacheStats mTiles;
};

void reportStats(const Stats& stats, std::uint32_t frameNumber, Debug::FrameStats& out);
} // namespace Nav
