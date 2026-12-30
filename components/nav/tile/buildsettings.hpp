#pragma once

#include <cstdint>

#include <components/debug/debuglog.hpp>

namespace Nav {
/// What a tile is built by: the same for every tile and every size.
struct BuildSettings {
    float mCellHeight = 0;
    float mCellSize = 0;
    float mDetailSampleDist = 0;
    float mDetailSampleMaxError = 0;
    float mMaxClimb = 0;
    float mMaxSimplificationError = 0;
    float mMaxSlope = 0;
    float mRecastScaleFactor = 0;
    float mSwimHeightScale = 0;
    std::int32_t mBorderSize = 0;
    std::int32_t mMaxEdgeLen = 0;
    /// The most polygons Detour has numbers for in a tile, links among them.
    std::int32_t mMaxPolygons = 0;

    std::int32_t mMaxVertsPerPoly = 0;
    std::int32_t mRegionMergeArea = 0;
    std::int32_t mRegionMinArea = 0;
    std::int32_t mTileSize = 0;
    Debug::Level mMaxLogLevel = Debug::Error;
};
} // namespace Nav
