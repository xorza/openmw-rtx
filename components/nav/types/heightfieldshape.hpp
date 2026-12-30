#pragma once

#include <cstddef>
#include <variant>

namespace Nav {
struct HeightfieldPlane {
    float mHeight;
};

/// Rows of heights along x, one row a step of y, which their owner keeps for as long as they stand.
struct HeightfieldSurface {
    const float* mHeights;
    std::size_t mSize;
};

using HeightfieldShape = std::variant<HeightfieldPlane, HeightfieldSurface>;
} // namespace Nav
