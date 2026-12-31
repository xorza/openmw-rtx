#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

#include <components/nav/mesh/detoursettings.hpp>
#include <components/nav/tile/buildsettings.hpp>

namespace Nav {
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
} // namespace Nav
