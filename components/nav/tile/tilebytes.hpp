#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include <components/misc/result.hpp>

#include "builderror.hpp"
#include "tileposition.hpp"

namespace Nav {
struct AgentVoxels;
struct BuildSettings;
struct OffMeshConnection;
class TileMesh;

struct DetourFree {
    void operator()(std::uint8_t* bytes) const;
};

/// A tile as Detour's mesh takes it, in Detour's own memory.
struct TileBytes {
    std::unique_ptr<std::uint8_t[], DetourFree> mData;
    std::int32_t mSize = 0;
};

/// The tile `mesh` makes at `position`, with those of `links` that start in it. `mesh` has something to walk on.
Result<TileBytes, BuildError> makeTileBytes(
    const TileMesh& mesh,
    std::span<const OffMeshConnection> links,
    const AgentVoxels& size,
    const TilePosition& position,
    const BuildSettings& settings
);
} // namespace Nav
