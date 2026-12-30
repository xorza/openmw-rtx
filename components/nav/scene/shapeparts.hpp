#pragma once

#include <vector>

#include <LinearMath/btTransform.h>
#include <LinearMath/btVector3.h>

#include <components/nav/types/areatype.hpp>

class btBvhTriangleMeshShape;
class btCollisionShape;

namespace Nav {
/// One mesh or box of a collision shape as it stood when it was told: what physics moves or scales after that is not
/// seen here, on any thread.
struct ShapePart {
    /// Before its scale, which no one changes. Null for a box.
    const btBvhTriangleMeshShape* mMesh = nullptr;

    /// A mesh's, or half a box's sides.
    btVector3 mScale{};
    btTransform mTransform{};
    AreaType mArea = AreaType_null;

    /// The box it lies in.
    btVector3 mLowest{};
    btVector3 mHighest{};

    friend bool operator==(const ShapePart& lhs, const ShapePart& rhs) {
        return lhs.mMesh == rhs.mMesh && lhs.mScale == rhs.mScale && lhs.mTransform == rhs.mTransform
            && lhs.mArea == rhs.mArea;
    }
};

/// Adds the parts of `shape` standing at `transform`. Throws `std::invalid_argument` for a shape that is no mesh, box
/// or compound of them.
void appendShapeParts(
    const btCollisionShape& shape,
    const btTransform& transform,
    AreaType area,
    std::vector<ShapePart>& parts
);
} // namespace Nav
