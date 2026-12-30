#pragma once

#include <cstddef>

namespace Nav {
struct SceneStats {
    std::size_t mObjects = 0;
    std::size_t mLands = 0;
    std::size_t mWaters = 0;
};
} // namespace Nav
