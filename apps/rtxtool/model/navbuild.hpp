#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "navspread.hpp"

namespace RtxTool {
/// What a place whose tiles are built together is.
enum class NavPlaceKind : std::uint8_t {
    Room,

    /// The tiles of an outdoor cell.
    Outdoors,

    Count,
};

/// What a walker stands on in a tile.
enum class NavMeshKind : std::uint8_t {
    Nothing,
    Ground,

    /// Water beside or under the ground.
    GroundAndWater,

    Water,

    Count,
};

std::string_view nameOf(NavPlaceKind kind);
std::string_view nameOf(NavMeshKind kind);

NavMeshKind kindOfMesh(bool hasGround, bool hasWater);

/// What the navigation mesh of a content's places came to, built into an empty store as the first start builds it.
struct NavBuild {
    std::size_t mThreads = 0;

    /// From the first place until every tile stood on the disk, and what the process took of its processors meanwhile,
    /// where the system says it.
    double mSeconds = 0.0;
    std::optional<double> mCpuSeconds;

    std::uint64_t mStoredBytes = 0;

    /// Of every tile's key and bytes.
    std::string mDigest;

    /// The milliseconds a thread was at each place, and the polygons of each mesh.
    std::array<NavSpread, static_cast<std::size_t>(NavPlaceKind::Count)> mPlaces;
    std::array<NavSpread, static_cast<std::size_t>(NavMeshKind::Count)> mMeshes;
};

std::string describeBuild(const NavBuild& build);

/// The record's `{"build": …}`.
std::string recordBuildLine(const NavBuild& build);
} // namespace RtxTool
