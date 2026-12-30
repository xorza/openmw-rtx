#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include "buildsettings.hpp"
#include "tilebounds.hpp"
#include "tileposition.hpp"
#include "tilerange.hpp"

namespace Nav {
inline float toNavMeshCoordinates(const BuildSettings& settings, float value) {
    return value * settings.mRecastScaleFactor;
}

inline osg::Vec2f toNavMeshCoordinates(const BuildSettings& settings, osg::Vec2f position) {
    return position * settings.mRecastScaleFactor;
}

inline osg::Vec3f toNavMeshCoordinates(const BuildSettings& settings, osg::Vec3f position) {
    std::swap(position.y(), position.z());
    return position * settings.mRecastScaleFactor;
}

inline TileBounds toNavMeshCoordinates(const BuildSettings& settings, const TileBounds& value) {
    return TileBounds{ .mMin = toNavMeshCoordinates(settings, value.mMin),
        .mMax = toNavMeshCoordinates(settings, value.mMax) };
}

inline float fromNavMeshCoordinates(const BuildSettings& settings, float value) {
    return value / settings.mRecastScaleFactor;
}

inline osg::Vec3f fromNavMeshCoordinates(const BuildSettings& settings, osg::Vec3f position) {
    const auto factor = 1.0f / settings.mRecastScaleFactor;
    position *= factor;
    std::swap(position.y(), position.z());
    return position;
}

// Returns value in NavMesh coordinates
inline float getTileSize(const BuildSettings& settings) {
    return static_cast<float>(settings.mTileSize) * settings.mCellSize;
}

inline std::int32_t getTilePosition(const BuildSettings& settings, float position) {
    const float v = std::floor(position / getTileSize(settings));
    if (v < static_cast<float>(std::numeric_limits<std::int32_t>::min())) {
        return std::numeric_limits<std::int32_t>::min();
    }
    if (v > static_cast<float>(std::numeric_limits<std::int32_t>::max() - 1)) {
        return std::numeric_limits<std::int32_t>::max() - 1;
    }
    return static_cast<std::int32_t>(v);
}

// Returns integer tile position for position in navmesh coordinates
inline TilePosition getTilePosition(const BuildSettings& settings, const osg::Vec2f& position) {
    return TilePosition(getTilePosition(settings, position.x()), getTilePosition(settings, position.y()));
}

// Returns integer tile position for position in navmesh coordinates
inline TilePosition getTilePosition(const BuildSettings& settings, const osg::Vec3f& position) {
    return getTilePosition(settings, osg::Vec2f(position.x(), position.z()));
}

// Returns tile bounds in navmesh coordinates
inline TileBounds makeTileBounds(const BuildSettings& settings, const TilePosition& tilePosition) {
    return TileBounds{
        .mMin = osg::Vec2f(static_cast<float>(tilePosition.x()), static_cast<float>(tilePosition.y()))
            * getTileSize(settings),
        .mMax = osg::Vec2f(static_cast<float>(tilePosition.x() + 1), static_cast<float>(tilePosition.y() + 1))
            * getTileSize(settings),
    };
}

// Returns border size relative to cell size
inline float getBorderSize(const BuildSettings& settings) {
    return static_cast<float>(settings.mBorderSize) * settings.mCellSize;
}

inline float getRealTileSize(const BuildSettings& settings) {
    return static_cast<float>(settings.mTileSize) * settings.mCellSize / settings.mRecastScaleFactor;
}

// Returns tile bounds in real coordinates
inline TileBounds makeRealTileBoundsWithBorder(const BuildSettings& settings, const TilePosition& tilePosition) {
    TileBounds result = makeTileBounds(settings, tilePosition);
    const float border = getBorderSize(settings);
    result.mMin -= osg::Vec2f(border, border);
    result.mMax += osg::Vec2f(border, border);
    result.mMin /= settings.mRecastScaleFactor;
    result.mMax /= settings.mRecastScaleFactor;
    return result;
}

/// The tiles whose middle lies in `bounds`, in the game's units: two that meet at an edge have no tile in common, and
/// leave none between them.
inline TileRange getTilesCentredIn(const BuildSettings& settings, const TileBounds& bounds) {
    const auto getFirstPast = [&](const osg::Vec2f& corner) {
        const osg::Vec2f position = toNavMeshCoordinates(settings, corner) / getTileSize(settings);
        return TilePosition(
            static_cast<std::int32_t>(std::ceil(position.x() - 0.5f)),
            static_cast<std::int32_t>(std::ceil(position.y() - 0.5f))
        );
    };
    return TileRange{ .mBegin = getFirstPast(bounds.mMin), .mEnd = getFirstPast(bounds.mMax) };
}

/// The tiles that what lies in `bounds`, in the game's units, is part of: those whose border it reaches among them.
inline TileRange getTilesReaching(const BuildSettings& settings, const TileBounds& bounds) {
    const float border = getBorderSize(settings);
    const osg::Vec2f reach(border, border);
    return TileRange{
        .mBegin = getTilePosition(settings, toNavMeshCoordinates(settings, bounds.mMin) - reach),
        .mEnd = getTilePosition(settings, toNavMeshCoordinates(settings, bounds.mMax) + reach) + TilePosition(1, 1),
    };
}
} // namespace Nav
