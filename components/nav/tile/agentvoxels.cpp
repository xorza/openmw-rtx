#include "agentvoxels.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include <components/nav/types/agentbounds.hpp>

#include "buildsettings.hpp"
#include "recastparams.hpp"

namespace Nav {
namespace {
/// What Recast asks of a border past the walker's radius (`rcConfig::borderSize`).
constexpr std::int32_t sBorderPastRadius = 3;

/// The least headroom `rcBuildCompactHeightfield` takes.
constexpr std::int32_t sHeightLeast = 3;
} // namespace

std::optional<AgentVoxels> toVoxels(const AgentBounds& bounds, const BuildSettings& settings) {
    const float across = settings.mRecastScaleFactor / settings.mCellSize;
    const float up = settings.mRecastScaleFactor / settings.mCellHeight;

    const auto radius = static_cast<std::int32_t>(std::ceil(getAgentRadius(bounds) * across));
    const auto height = static_cast<std::int32_t>(std::ceil(getAgentHeight(bounds) * up));
    if (radius < 1 || height < sHeightLeast) {
        return std::nullopt;
    }

    // Down, which with the level taken down as well gives the voxel the feet are in, or the one above.
    const float swimDepth = (1.0f + settings.mSwimHeightScale) * bounds.mHalfExtents.z();
    return AgentVoxels{ .mRadius = std::min(radius, std::max(1, settings.mBorderSize - sBorderPastRadius)),
        .mHeight = height,
        .mSwimDepth = static_cast<std::int32_t>(std::floor(swimDepth * up)) };
}

std::int32_t getBorder(const AgentVoxels& size, const BuildSettings& settings) {
    return std::min(size.mRadius + sBorderPastRadius, settings.mBorderSize);
}
} // namespace Nav
