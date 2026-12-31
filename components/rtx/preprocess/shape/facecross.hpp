#pragma once

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace Rtx {
/// A triangle's cross product as the shape passes read a face: its unit normal, nought for a
/// triangle with no area, and its area twice over. One rounding rule for a face, which every
/// pass reads alike.
struct FaceCross {
    glm::vec3 mUnit;
    float mTwiceArea = 0.0f;

    static FaceCross of(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        const glm::vec3 cross = glm::cross(b - a, c - a);
        const float length = glm::length(cross);
        return FaceCross{ .mUnit = length > 0.0f ? cross / length : glm::vec3(), .mTwiceArea = length };
    }
};
} // namespace Rtx
