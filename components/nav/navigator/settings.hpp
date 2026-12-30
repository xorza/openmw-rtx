#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

#include <components/debug/debuglog.hpp>
#include <components/nav/tile/buildsettings.hpp>

namespace Nav {
struct DetourSettings {
    std::int32_t mMaxNavMeshQueryNodes = 0;
    std::size_t mMaxPolygonPathSize = 0;
    std::size_t mMaxSmoothPathSize = 0;
};

struct Settings {
    bool mEnabled = true;
    bool mEnableNavMeshDiskCache = false;
    BuildSettings mRecast;
    DetourSettings mDetour;
    std::int32_t mWaitUntilMinDistanceToPlayer = 0;
    std::int32_t mMaxTilesNumber = 0;
    std::size_t mAsyncNavMeshUpdaterThreads = 0;
    std::chrono::milliseconds mMinUpdateInterval{};
};

Settings makeSettingsFromSettingsManager(Debug::Level maxLogLevel);
} // namespace Nav
