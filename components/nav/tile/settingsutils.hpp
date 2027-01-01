#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <osg/Vec3f>

#include "buildsettings.hpp"
#include "tilebounds.hpp"
#include "tileposition.hpp"
#include "tilerange.hpp"

namespace Nav {
inline float toNavMeshCoordinates(const BuildSettings& settings, float value) {
    return value * settings.mRecastScaleFactor;
}

inline glm::vec2 toNavMeshCoordinates(const BuildSettings& settings, glm::vec2 position) {
    return position * settings.mRecastScaleFactor;
}

inline glm::vec3 toNavMeshCoordinates(const BuildSettings& settings, glm::vec3 position) {
    std::swap(position.y, position.z);
    return position * settings.mRecastScaleFactor;
}

/// A place the game asks about, in its own vectors, which end here and begin again below.
inline glm::vec3 toNavMeshCoordinates(const BuildSettings& settings, const osg::Vec3f& position) {
    return toNavMeshCoordinates(settings, glm::vec3(position.x(), position.y(), position.z()));
}

inline float fromNavMeshCoordinates(const BuildSettings& settings, float value) {
    return value / settings.mRecastScaleFactor;
}

inline osg::Vec3f fromNavMeshCoordinates(const BuildSettings& settings, const glm::vec3& position) {
    const glm::vec3 scaled = position * (1.0f / settings.mRecastScaleFactor);
    return osg::Vec3f(scaled.x, scaled.z, scaled.y);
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
inline TilePosition getTilePosition(const BuildSettings& settings, const glm::vec2& position) {
    return TilePosition(getTilePosition(settings, position.x), getTilePosition(settings, position.y));
}

// Returns integer tile position for position in navmesh coordinates
inline TilePosition getTilePosition(const BuildSettings& settings, const glm::vec3& position) {
    return getTilePosition(settings, glm::vec2(position.x, position.z));
}

// Returns border size relative to cell size
inline float getBorderSize(const BuildSettings& settings) {
    return static_cast<float>(settings.mBorderSize) * settings.mCellSize;
}

inline float getRealTileSize(const BuildSettings& settings) {
    return static_cast<float>(settings.mTileSize) * settings.mCellSize / settings.mRecastScaleFactor;
}

/// A tile and its border, in the game's units from the tile's corner: the same box for every tile, so that equal ground
/// is cut the same wherever it lies.
inline TileBounds makeTileBoxWithBorder(const BuildSettings& settings) {
    const float low = -getBorderSize(settings) / settings.mRecastScaleFactor;
    const float high = (getTileSize(settings) + getBorderSize(settings)) / settings.mRecastScaleFactor;
    return TileBounds{ .mMin = glm::vec2(low, low), .mMax = glm::vec2(high, high) };
}

/// The tiles whose middle lies in `bounds`, in the game's units: two that meet at an edge have no tile in common, and
/// leave none between them.
inline TileRange getTilesCentredIn(const BuildSettings& settings, const TileBounds& bounds) {
    const auto getFirstPast = [&](const glm::vec2& corner) {
        const glm::vec2 position = toNavMeshCoordinates(settings, corner) / getTileSize(settings);
        return TilePosition(
            static_cast<std::int32_t>(std::ceil(position.x - 0.5f)),
            static_cast<std::int32_t>(std::ceil(position.y - 0.5f))
        );
    };
    return TileRange{ .mBegin = getFirstPast(bounds.mMin), .mEnd = getFirstPast(bounds.mMax) };
}

/// The tiles that `place`, in the mesh's units, lies in or in the border of.
inline TileRange getTilesAround(const BuildSettings& settings, const glm::vec3& place) {
    const float border = getBorderSize(settings);
    return TileRange{
        .mBegin = getTilePosition(settings, glm::vec2(place.x, place.z) - border),
        .mEnd = getTilePosition(settings, glm::vec2(place.x, place.z) + border) + TilePosition(1, 1),
    };
}

/// The tiles that what lies in `bounds`, in the game's units, is part of: those whose border it reaches among them.
inline TileRange getTilesReaching(const BuildSettings& settings, const TileBounds& bounds) {
    const float border = getBorderSize(settings);
    const glm::vec2 reach(border, border);
    return TileRange{
        .mBegin = getTilePosition(settings, toNavMeshCoordinates(settings, bounds.mMin) - reach),
        .mEnd = getTilePosition(settings, toNavMeshCoordinates(settings, bounds.mMax) + reach) + TilePosition(1, 1),
    };
}
} // namespace Nav
