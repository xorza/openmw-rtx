// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// What draws the mesh here is altered from Recast's DebugUtils (github.com/recastnavigation/recastnavigation), and not
// the original.

#include "recastmeshgroup.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <osg/Group>
#include <osg/Math>
#include <osg/Vec3f>

#include <components/common/math/math.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/tilegeometry.hpp>

#include "detourdebugdraw.hpp"
#include "navigationcolours.hpp"

namespace Nav {
namespace {
/// Lit from above and one side, and brown where it is too steep.
std::uint32_t getColour(const glm::vec3& normal, const bool isWalkable) {
    const auto light = static_cast<std::uint32_t>(220 * (2 + normal.x + normal.y) / 4);
    if (isWalkable) {
        return NavigationColours::pack(light, light, light);
    }
    const auto mix = [&](const std::uint32_t steep) { return (light * (255 - 64) + steep * 64) / 255; };
    return NavigationColours::pack(mix(192), mix(128), mix(0));
}
} // namespace

osg::ref_ptr<osg::Group> createRecastMeshGroup(
    const TileGeometry& geometry,
    const osg::Vec3f& corner,
    const BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
) {
    osg::ref_ptr<osg::Group> group(new osg::Group);
    DebugDraw debugDraw(*group, debugDrawStateSet, corner, 1.0f);
    const float leastWalkable = std::cos(osg::DegreesToRadians(settings.mMaxSlope));
    debugDraw.begin(osg::PrimitiveSet::TRIANGLES);
    for (std::size_t i = 0; i < geometry.mIndices.size(); i += 3) {
        const auto at = [&](const std::size_t place) {
            const glm::vec3& vertex = geometry.mVertices[static_cast<std::size_t>(geometry.mIndices[i + place])];
            return glm::vec3(vertex.x, vertex.z, vertex.y);
        };
        glm::vec3 normal = glm::cross(at(1) - at(0), at(2) - at(0));
        Common::normalizeInPlace(normal);
        const std::uint32_t colour = getColour(normal, normal.y >= leastWalkable);
        for (std::size_t j = 0; j < 3; ++j) {
            debugDraw.addVertex(at(j), colour);
        }
    }
    debugDraw.end();
    return group;
}
} // namespace Nav
