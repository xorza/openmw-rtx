#pragma once

#include <cstddef>
#include <cstdint>

namespace Nav {
struct DetourSettings {
    std::int32_t mMaxNavMeshQueryNodes = 0;
    std::size_t mMaxPolygonPathSize = 0;
    std::size_t mMaxSmoothPathSize = 0;
};
} // namespace Nav
