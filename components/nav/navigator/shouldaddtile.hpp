#pragma once

#include <cmath>
#include <cstdint>

#include <osg/Math>

#include <components/nav/tile/tileposition.hpp>

namespace Nav {
/// Whether `tile` lies in the circle of `maxTiles` tiles about the player's.
inline bool shouldAddTile(const TilePosition& tile, const TilePosition& playerTile, const std::int32_t maxTiles) {
    const TilePosition offset = tile - playerTile;
    const float distance = std::sqrt(static_cast<float>(osg::square(offset.x()) + osg::square(offset.y())));
    return std::ceil(osg::PI * osg::square(distance)) <= maxTiles;
}
} // namespace Nav
