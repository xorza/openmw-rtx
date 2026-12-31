#include "skymesh.hpp"

#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <osg/Array>
#include <osg/Geometry>
#include <osg/Transform>

#include <components/common/math/math.hpp>
#include <components/convert/convert.hpp>

namespace Rtx {
bool placedVertices(const osg::Geometry& geometry, const osg::NodePath& path, std::vector<glm::vec3>& into) {
    const auto* vertices = dynamic_cast<const osg::Vec3Array*>(geometry.getVertexArray());
    if (vertices == nullptr) {
        return false;
    }

    const glm::mat4 placed(Convert::toGlm(osg::computeLocalToWorld(path)));
    into.reserve(into.size() + vertices->size());
    for (const glm::vec3& vertex : Convert::asGlm(vertices->asVector())) {
        into.push_back(Common::transformPoint(placed, vertex));
    }
    return true;
}
} // namespace Rtx
