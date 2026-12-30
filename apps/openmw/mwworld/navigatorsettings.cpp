#include "navigatorsettings.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>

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

Nav::BuildSettings makeRecastSettingsFromSettingsManager(Debug::Level maxLogLevel) {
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
    result.mMaxLogLevel = maxLogLevel;

    return result;
}

Nav::DetourSettings makeDetourSettingsFromSettingsManager() {
    Nav::DetourSettings result;

    result.mMaxNavMeshQueryNodes = Settings::navigator().mMaxNavMeshQueryNodes;
    result.mMaxPolygonPathSize = Settings::navigator().mMaxPolygonPathSize;
    result.mMaxSmoothPathSize = Settings::navigator().mMaxSmoothPathSize;

    return result;
}
} // namespace

Nav::Settings makeNavigatorSettings(Debug::Level maxLogLevel) {
    Nav::Settings result;

    result.mEnabled = Settings::navigator().mEnable;
    result.mRecast = makeRecastSettingsFromSettingsManager(maxLogLevel);
    result.mDetour = makeDetourSettingsFromSettingsManager();

    const NavMeshLimits limits = getNavMeshTileLimits(Settings::navigator().mMaxPolygonsPerTile);

    result.mRecast.mMaxPolygons = limits.mMaxPolys;

    result.mMaxTilesNumber = std::min(limits.mMaxTiles, Settings::navigator().mMaxTilesNumber.get());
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
