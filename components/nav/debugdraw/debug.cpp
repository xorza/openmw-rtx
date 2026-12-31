#include "debug.hpp"

#include <cstdint>
#include <ostream>
#include <type_traits>

#include <osg/io_utils>

#include <components/common/math/glmio.hpp> // IWYU pragma: keep: glm's operator<<, which the bounds are written with
#include <components/nav/mesh/detoursettings.hpp>
#include <components/nav/tile/tilerange.hpp>

namespace Nav {
std::ostream& operator<<(std::ostream& stream, const TileBounds& value) {
    return stream << "TileBounds {" << value.mMin << ", " << value.mMax << "}";
}

std::ostream& operator<<(std::ostream& stream, Status value) {
#define OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(name)                                                   \
    case Status::name:                                                                                                 \
        return stream << "Nav::Status::" #name;
    switch (value) {
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(Success)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(PartialPath)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(NavMeshNotFound)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(StartPolygonNotFound)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(EndPolygonNotFound)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(TargetPolygonNotFound)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(MoveAlongSurfaceFailed)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(FindPathOverPolygonsFailed)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(InitNavMeshQueryFailed)
        OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE(FindStraightPathFailed)
    }
#undef OPENMW_COMPONENTS_DETOURNAVIGATOR_DEBUG_STATUS_MESSAGE
    return stream << "Nav::Error::" << static_cast<std::int32_t>(value);
}

std::ostream& operator<<(std::ostream& s, CollisionShapeType v) {
    switch (v) {
        case CollisionShapeType::Aabb:
            return s << "CollisionShapeType::Aabb";
        case CollisionShapeType::RotatingBox:
            return s << "CollisionShapeType::RotatingBox";
        case CollisionShapeType::Cylinder:
            return s << "CollisionShapeType::Cylinder";
    }
    return s << "CollisionShapeType::"
             << static_cast<std::uint32_t>(static_cast<std::underlying_type_t<CollisionShapeType>>(v));
}

std::ostream& operator<<(std::ostream& s, const AgentBounds& v) {
    return s << "AgentBounds {" << v.mShapeType << ", {" << v.mHalfExtents.x() << ", " << v.mHalfExtents.y() << ", "
             << v.mHalfExtents.z() << "}}";
}

std::ostream& operator<<(std::ostream& stream, const Flag value) {
    switch (value) {
        case Flag_none:
            return stream << "none";
        case Flag_walk:
            return stream << "walk";
        case Flag_swim:
            return stream << "swim";
        case Flag_openDoor:
            return stream << "openDoor";
        case Flag_usePathgrid:
            return stream << "usePathgrid";
    }

    return stream;
}

std::ostream& operator<<(std::ostream& stream, const WriteFlags& value) {
    if (value.mValue == Flag_none) {
        return stream << Flag_none;
    }
    bool first = true;
    for (const auto flag : { Flag_walk, Flag_swim, Flag_openDoor, Flag_usePathgrid }) {
        if (value.mValue & flag) {
            if (!first) {
                stream << " | ";
            }
            first = false;
            stream << flag;
        }
    }

    return stream;
}

std::ostream& operator<<(std::ostream& stream, AreaType value) {
    switch (value) {
        case AreaType_null:
            return stream << "null";
        case AreaType_water:
            return stream << "water";
        case AreaType_door:
            return stream << "door";
        case AreaType_pathgrid:
            return stream << "pathgrid";
        case AreaType_ground:
            return stream << "ground";
    }
    return stream << "unknown area type ("
                  << static_cast<std::uint32_t>(static_cast<std::underlying_type_t<AreaType>>(value)) << ")";
}

std::ostream& operator<<(std::ostream& stream, const TileRange& value) {
    return stream << "TileRange {" << value.mBegin << ", " << value.mEnd << "}";
}

std::ostream& operator<<(std::ostream& stream, const AreaCosts& value) {
    return stream << "AreaCosts {"
                  << ".mWater = " << value.mWater << ", .mDoor = " << value.mDoor
                  << ", .mPathgrid = " << value.mPathgrid << ", .mGround = " << value.mGround << "}";
}

std::ostream& operator<<(std::ostream& stream, const DetourSettings& value) {
    return stream << "DetourSettings {"
                  << ".mMaxNavMeshQueryNodes = " << value.mMaxNavMeshQueryNodes
                  << ", .mMaxPolygonPathSize = " << value.mMaxPolygonPathSize
                  << ", .mMaxSmoothPathSize = " << value.mMaxSmoothPathSize << "}";
}
} // namespace Nav
