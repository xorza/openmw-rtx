#include "navigatorsettings.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>

#include <components/debug/debuglog.hpp>
#include <components/misc/constants.hpp>
#include <components/nav/mesh/detoursettings.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/settings/values.hpp>

namespace MWWorld {
namespace {
struct NavMeshLimits {
    std::int32_t mMaxTiles;
    std::int32_t mMaxPolys;
};

template <class T>
std::uint32_t getMinValuableBitsNumber(const T value) {
    std::uint32_t power = 0;
    while (power < sizeof(T) * 8 && (static_cast<T>(1) << power) < value) {
        ++power;
    }
    return power;
}

NavMeshLimits getNavMeshTileLimits(const std::int32_t maxPolygons) {
    // Max tiles and max polys affect how the tile IDs are caculated.
    // There are 22 bits available for identifying a tile and a polygon.
    constexpr std::int32_t polysAndTilesBits = 22;
    const std::uint32_t polysBits = getMinValuableBitsNumber(maxPolygons);

    if (polysBits >= polysAndTilesBits) {
        throw std::invalid_argument("Too many polygons per tile: " + std::to_string(maxPolygons));
    }

    const std::uint32_t tilesBits = polysAndTilesBits - polysBits;

    return NavMeshLimits{
        .mMaxTiles = (1 << tilesBits),
        .mMaxPolys = (1 << polysBits),
    };
}

Nav::BuildSettings makeRecastSettingsFromSettingsManager() {
    Nav::BuildSettings result;

    result.mBorderSize = Settings::navigator().mBorderSize;
    result.mCellHeight = Settings::navigator().mCellHeight;
    result.mCellSize = Settings::navigator().mCellSize;
    result.mDetailSampleDist = Settings::navigator().mDetailSampleDist;
    result.mDetailSampleMaxError = Settings::navigator().mDetailSampleMaxError;
    result.mMaxClimb = Constants::sStepSizeUp;
    result.mMaxSimplificationError = Settings::navigator().mMaxSimplificationError;
    result.mMaxSlope = Constants::sMaxSlope;
    result.mRecastScaleFactor = Settings::navigator().mRecastScaleFactor;
    result.mSwimHeightScale = 0;
    result.mMaxEdgeLen = Settings::navigator().mMaxEdgeLen;
    result.mMaxVertsPerPoly = Settings::navigator().mMaxVertsPerPoly;
    result.mRegionMergeArea = Settings::navigator().mRegionMergeArea;
    result.mRegionMinArea = Settings::navigator().mRegionMinArea;
    result.mTileSize = Settings::navigator().mTileSize;

    return result;
}

Nav::DetourSettings makeDetourSettingsFromSettingsManager() {
    Nav::DetourSettings result;

    result.mMaxNavMeshQueryNodes = Settings::navigator().mMaxNavMeshQueryNodes;
    result.mMaxPolygonPathSize = std::max<std::size_t>(1, Settings::navigator().mMaxPolygonPathSize);
    result.mMaxSmoothPathSize = std::max<std::size_t>(1, Settings::navigator().mMaxSmoothPathSize);

    return result;
}
} // namespace

Nav::Settings makeNavigatorSettings() {
    Nav::Settings result;

    result.mEnabled = Settings::navigator().mEnable;
    result.mRecast = makeRecastSettingsFromSettingsManager();
    result.mDetour = makeDetourSettingsFromSettingsManager();

    const NavMeshLimits limits = getNavMeshTileLimits(Settings::navigator().mMaxPolygonsPerTile);

    result.mRecast.mMaxPolygons = limits.mMaxPolys;

    // The settings let nought through, for which a mesh and a path have no room at all.
    result.mMaxTilesNumber = std::clamp(Settings::navigator().mMaxTilesNumber.get(), 1, limits.mMaxTiles);
    result.mWaitUntilMinDistanceToPlayer = Settings::navigator().mWaitUntilMinDistanceToPlayer;
    result.mAsyncNavMeshUpdaterThreads = Settings::navigator().mAsyncNavMeshUpdaterThreads;
    result.mMinUpdateInterval = std::chrono::milliseconds(Settings::navigator().mMinUpdateIntervalMs);
    result.mEnableNavMeshDiskCache = Settings::navigator().mEnableNavMeshDiskCache;

    if (result.mMaxTilesNumber < Settings::navigator().mMaxTilesNumber.get()) {
        Log(
            Debug::Warning
        ) << "Navigator max tiles number is adjusted due to limitation on number of bits for tile identifier: "
          << result.mMaxTilesNumber;
    }

    return result;
}
} // namespace MWWorld
