#pragma once

#include <cstdint>

namespace Nav {
/// A corner of a tile's polygons, in columns and rows from the tile's corner and in voxels from its bottom. A tile is
/// stored with its corners as they stand here.
struct VoxelCorner {
    std::uint16_t mColumn = 0;
    std::uint16_t mRow = 0;
    std::int32_t mHeight = 0;

    bool operator==(const VoxelCorner&) const = default;
};
} // namespace Nav
