#pragma once

#include <chrono>

#include <components/detournavigator/tilecachedrecastmeshmanager.hpp>

namespace DetourNavigator
{
    namespace Tests
    {
        constexpr std::chrono::milliseconds restTime(250);

        /// Everything the manager was told of rests where it was told: one `settle` that sees the tellings and one
        /// a rest time after it.
        inline void letRest(TileCachedRecastMeshManager& manager)
        {
            const std::chrono::nanoseconds seen = std::chrono::hours(1);
            manager.settle(seen, restTime, nullptr);
            manager.settle(seen + restTime, restTime, nullptr);
        }
    }
}
