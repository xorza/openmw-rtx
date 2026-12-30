#pragma once

#include <cstddef>

namespace Nav {
struct NavMeshTilesCacheStats {
    std::size_t mBytes = 0;
    std::size_t mTiles = 0;
    std::size_t mHitCount = 0;
    std::size_t mGetCount = 0;
};
} // namespace Nav
