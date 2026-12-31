#include "shapeparts.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <BulletCollision/CollisionShapes/btScaledBvhTriangleMeshShape.h>

#include <components/bullethelpers/transformboundingbox.hpp>

namespace Nav {
void appendShapeParts(
    const btCollisionShape& shape,
    const btTransform& transform,
    const AreaType area,
    std::vector<ShapePart>& parts
) {
    if (shape.isCompound()) {
        const auto& compound = static_cast<const btCompoundShape&>(shape);
        for (std::int32_t i = 0; i < compound.getNumChildShapes(); ++i) {
            appendShapeParts(*compound.getChildShape(i), transform * compound.getChildTransform(i), area, parts);
        }
        return;
    }

    ShapePart part{ .mTransform = transform, .mArea = area };
    switch (shape.getShapeType()) {
        case SCALED_TRIANGLE_MESH_SHAPE_PROXYTYPE: {
            const auto& scaled = static_cast<const btScaledBvhTriangleMeshShape&>(shape);
            part.mMesh = scaled.getChildShape();
            part.mScale = scaled.getLocalScaling();
            const btVector3 one = part.mMesh->getLocalAabbMin() * part.mScale;
            const btVector3 other = part.mMesh->getLocalAabbMax() * part.mScale;
            part.mLowest = BulletHelpers::min(one, other);
            part.mHighest = BulletHelpers::max(one, other);
            break;
        }
        case BOX_SHAPE_PROXYTYPE:
            part.mScale = static_cast<const btBoxShape&>(shape).getHalfExtentsWithMargin();
            part.mLowest = -part.mScale;
            part.mHighest = part.mScale;
            break;
        default:
            throw std::invalid_argument(
                std::string("the navigator takes no collision shape of the kind ") + shape.getName()
            );
    }
    BulletHelpers::transformBoundingBox(transform, part.mLowest, part.mHighest);
    parts.push_back(part);
}
} // namespace Nav
