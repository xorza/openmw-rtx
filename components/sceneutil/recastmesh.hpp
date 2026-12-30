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
} // namespace Nav

namespace SceneUtil {
/// Draws the ground of a tile, whose vertices are told from `corner`, by whether it is too steep to walk.
osg::ref_ptr<osg::Group> createRecastMeshGroup(
    const Nav::TileGeometry& geometry,
    const osg::Vec3f& corner,
    const Nav::BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
);
} // namespace SceneUtil
