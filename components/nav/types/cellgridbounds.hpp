#pragma once

#include <cstdint>

#include <osg/Vec2i>

namespace Nav {
/// The square of cells that is loaded.
struct CellGridBounds {
    osg::Vec2i mCenter;
    std::int32_t mHalfSize = 0;

    /// A cell's side, in the game's units.
    std::int32_t mCellSize = 0;
};
} // namespace Nav
