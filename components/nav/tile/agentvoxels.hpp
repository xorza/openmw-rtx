#pragma once

#include <compare>
#include <cstdint>
#include <optional>

namespace Nav {
struct AgentBounds;
struct BuildSettings;

/// All that a tile's polygons depend on in a walker, in voxels: two sizes that come to the same voxels share a mesh.
struct AgentVoxels {
    std::int32_t mRadius = 0;
    std::int32_t mHeight = 0;

    /// How far under the water's surface its feet hang as it swims.
    std::int32_t mSwimDepth = 0;

    auto operator<=>(const AgentVoxels&) const = default;
};

/// `bounds` in voxels, or nothing for a walker too low or too thin to build for.
///
/// **A walker wider than the border has room for paths at the widest that fits.** Past that the ground is worn away
/// from edges a tile cannot see, and two tiles no longer meet.
std::optional<AgentVoxels> toVoxels(const AgentBounds& bounds, const BuildSettings& settings);

/// How many columns past a tile's edge a walker of `size` needs, so that what wears its ground away there is seen from
/// both sides: what Recast asks for, no more than the setting.
std::int32_t getBorder(const AgentVoxels& size, const BuildSettings& settings);
} // namespace Nav
