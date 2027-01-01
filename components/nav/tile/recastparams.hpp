#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>

#include <osg/Vec3f>

#include <components/nav/types/agentbounds.hpp>

#include "buildsettings.hpp"

namespace Nav {
/// The furthest a corner or a water's level may lie, in Recast's units: past it a float tells no voxel from the next.
inline constexpr float sCoordinateMost = static_cast<float>(1 << 22);

// The field also addresses the voxel past the last span and the one above it.
inline constexpr bool fitsWorldVoxel(const double voxel) {
    return voxel >= std::numeric_limits<std::int32_t>::lowest()
        && voxel <= std::numeric_limits<std::int32_t>::max() - 2;
}

/// How many voxels up a walker steps.
inline std::int32_t getClimbVoxels(const BuildSettings& settings) {
    return static_cast<std::int32_t>(
        std::floor(settings.mMaxClimb * settings.mRecastScaleFactor / settings.mCellHeight)
    );
}

inline float getAgentHeight(const AgentBounds& agentBounds) {
    return 2.0f * agentBounds.mHalfExtents.z();
}

/// How far under the water's surface a walker's feet hang as it swims, in the game's units.
inline float getSwimDepth(const AgentBounds& agentBounds, const BuildSettings& settings) {
    return (1.0f + settings.mSwimHeightScale) * agentBounds.mHalfExtents.z();
}

inline float getAgentRadius(const AgentBounds& agentBounds) {
    switch (agentBounds.mShapeType) {
        case CollisionShapeType::Aabb:
            return std::max(agentBounds.mHalfExtents.x(), agentBounds.mHalfExtents.y()) * std::numbers::sqrt2_v<float>;
        case CollisionShapeType::RotatingBox:
            return agentBounds.mHalfExtents.x();
        case CollisionShapeType::Cylinder:
            return std::max(agentBounds.mHalfExtents.x(), agentBounds.mHalfExtents.y());
    }
    assert(false && "Unsupported agent shape type");
    return 0;
}
} // namespace Nav
