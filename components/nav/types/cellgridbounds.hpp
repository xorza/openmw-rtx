#pragma once

#include <cstdint>

#include <osg/Vec2i>

namespace Nav {
struct CellGridBounds {
    osg::Vec2i mCenter;
    std::int32_t mHalfSize{};
};
} // namespace Nav
