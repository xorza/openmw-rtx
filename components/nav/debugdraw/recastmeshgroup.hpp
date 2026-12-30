#pragma once

#include <osg/ref_ptr>

namespace osg {
class Group;
class StateSet;
class Vec3f;
} // namespace osg

namespace Nav {
struct BuildSettings;
struct TileGeometry;

/// Draws the ground of a tile, whose vertices are told from `corner`, by whether it is too steep to walk.
osg::ref_ptr<osg::Group> createRecastMeshGroup(
    const TileGeometry& geometry,
    const osg::Vec3f& corner,
    const BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
);
} // namespace Nav
