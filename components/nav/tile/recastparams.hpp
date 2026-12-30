#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

#include <osg/Vec3f>

#include <components/nav/types/agentbounds.hpp>

namespace Nav {
inline float getAgentHeight(const AgentBounds& agentBounds) {
    return 2.0f * agentBounds.mHalfExtents.z();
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
