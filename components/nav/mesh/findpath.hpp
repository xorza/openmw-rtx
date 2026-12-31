#pragma once

#include <vector>

#include <osg/Vec3f>

#include "pathrequest.hpp"

namespace Nav {
struct BuildSettings;
struct MeshQueries;

/// Fills `path` with the way `request` asks for, for a walker of `halfExtents`: from where the mesh is nearest to its
/// start. All in the game's units.
FoundPath findPath(
    MeshQueries& queries,
    const BuildSettings& settings,
    const osg::Vec3f& halfExtents,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
);
} // namespace Nav
