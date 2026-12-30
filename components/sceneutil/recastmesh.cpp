#include "recastmesh.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include <RecastDebugDraw.h>
#include <osg/Group>
#include <osg/Vec3f>

#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/tilegeometry.hpp>

#include "detourdebugdraw.hpp"

namespace SceneUtil {
osg::ref_ptr<osg::Group> createRecastMeshGroup(
    const Nav::TileGeometry& geometry,
    const osg::Vec3f& corner,
    const Nav::BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
) {
    osg::ref_ptr<osg::Group> group(new osg::Group);
    // Recast has its height second.
    std::vector<float> vertices;
    vertices.reserve(3 * geometry.mVertices.size());
    for (const osg::Vec3f& vertex : geometry.mVertices) {
        vertices.insert(vertices.end(), { vertex.x(), vertex.z(), vertex.y() });
    }
    std::vector<float> normals;
    normals.reserve(geometry.mIndices.size());
    for (std::size_t i = 0; i < geometry.mIndices.size(); i += 3) {
        const auto at = [&](const std::size_t place) {
            const float* const vertex = &vertices[3 * static_cast<std::size_t>(geometry.mIndices[i + place])];
            return osg::Vec3f(vertex[0], vertex[1], vertex[2]);
        };
        osg::Vec3f normal = (at(1) - at(0)) ^ (at(2) - at(0));
        normal.normalize();
        normals.insert(normals.end(), { normal.x(), normal.y(), normal.z() });
    }

    DebugDraw debugDraw(*group, debugDrawStateSet, corner, 1.0f);
    duDebugDrawTriMeshSlope(
        &debugDraw, vertices.data(), static_cast<std::int32_t>(geometry.mVertices.size()), geometry.mIndices.data(),
        normals.data(), static_cast<std::int32_t>(geometry.mIndices.size() / 3), settings.mMaxSlope,
        1.0f / (settings.mCellSize * 10.0f)
    );
    return group;
}
} // namespace SceneUtil
