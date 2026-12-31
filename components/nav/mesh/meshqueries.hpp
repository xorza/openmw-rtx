#pragma once

#include <vector>

#include <osg/Vec3f>

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/polygonref.hpp>

#include "islands.hpp"

namespace Nav {
struct DetourSettings;
class TileGraph;

/// All a mesh is asked with, and the memory it is asked in, kept from one question to the next.
struct MeshQueries {
    /// Of `graph`, which outlives this.
    MeshQueries(const TileGraph& graph, const DetourSettings& settings);
    ~MeshQueries() = default;

    MeshQueries(const MeshQueries&) = delete;
    MeshQueries& operator=(const MeshQueries&) = delete;

    const TileGraph& mGraph;

    /// The search for a goal that can be got to.
    GraphSearch mWhole;

    /// The search for the nearest place to one that cannot, which visits all it may: a shorter one.
    GraphSearch mNearest;
    Islands mIslands;

    std::vector<PolygonRef> mPolygons;
    std::vector<osg::Vec3f> mCorners;
};
} // namespace Nav
