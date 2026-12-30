#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include "islands.hpp"

namespace Nav {
struct DetourSettings;

/// All a mesh is asked with, and the memory it is asked in, kept from one question to the next.
struct MeshQueries {
    /// Of `mesh`, which outlives this and has room for `tilesMost` tiles.
    MeshQueries(const dtNavMesh& mesh, const DetourSettings& settings, std::size_t tilesMost);
    ~MeshQueries() = default;

    MeshQueries(const MeshQueries&) = delete;
    MeshQueries& operator=(const MeshQueries&) = delete;

    /// The search for a goal that can be got to.
    dtNavMeshQuery mWhole;

    /// The search for the nearest place to one that cannot, which visits all it may: a shorter one.
    dtNavMeshQuery mNearest;
    Islands mIslands;

    std::vector<dtPolyRef> mPolygons;
    std::vector<float> mCorners;
};
} // namespace Nav
