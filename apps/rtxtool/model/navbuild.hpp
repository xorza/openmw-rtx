#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "navspread.hpp"

namespace RtxTool {
class BlockFile;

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

/// The meshes of a place, each by a digest of its bytes alone, so two builds compare whose keys differ. In order.
struct PlaceMeshes {
    std::string mPlace;
    std::vector<std::uint64_t> mMeshes;

    bool operator==(const PlaceMeshes&) const = default;
};

/// How many of a place's meshes are not what they were.
struct PlaceMoved {
    std::string mPlace;
    std::size_t mMoved = 0;
    std::size_t mMeshes = 0;

    bool operator==(const PlaceMoved&) const = default;
};

/// The places of either whose meshes differ, one that stands on one side alone with all it has: by their names.
std::vector<PlaceMoved> findMoved(std::span<const PlaceMeshes> now, std::span<const PlaceMeshes> before);

/// The record as `readMeshes` takes it back.
std::string describeMeshes(std::span<const PlaceMeshes> places);
std::vector<PlaceMeshes> readMeshes(const BlockFile& file);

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

    std::vector<PlaceMeshes> mPlaceMeshes;
};

std::string describeBuild(const NavBuild& build);

/// The record's `{"build": …}`.
std::string recordBuildLine(const NavBuild& build);
} // namespace RtxTool
