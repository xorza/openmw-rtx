#pragma once

#include <cstdint>
#include <limits>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace Common {
/// A box along the axes, empty until something is put in it. An empty one holds no point, and joining it to another
/// changes nothing.
template <class T>
struct Aabb {
    glm::vec<3, T> mMin{ std::numeric_limits<T>::max() };
    glm::vec<3, T> mMax{ std::numeric_limits<T>::lowest() };

    /// Whether it holds nothing. A box with no number along an axis is empty too.
    bool isEmpty() const { return !(mMax.x >= mMin.x && mMax.y >= mMin.y && mMax.z >= mMin.z); }

    /// Grows to hold `point`. A coordinate that is no number moves nothing along its axis.
    void expandBy(const glm::vec<3, T>& point) {
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            if (point[axis] < mMin[axis]) {
                mMin[axis] = point[axis];
            }
            if (point[axis] > mMax[axis]) {
                mMax[axis] = point[axis];
            }
        }
    }

    void expandBy(const Aabb& other) {
        if (!other.isEmpty()) {
            expandBy(other.mMin);
            expandBy(other.mMax);
        }
    }

    /// One of its eight corners: the low bit of `index` picks the far side in x, the next in y, the third in z.
    glm::vec<3, T> corner(const std::uint32_t index) const {
        return glm::vec<3, T>(
            (index & 1u) != 0 ? mMax.x : mMin.x, (index & 2u) != 0 ? mMax.y : mMin.y,
            (index & 4u) != 0 ? mMax.z : mMin.z
        );
    }

    glm::vec<3, T> center() const { return (mMin + mMax) * T(0.5); }

    glm::vec<3, T> size() const { return mMax - mMin; }

    /// Whether `point` stands in it, its faces included.
    bool contains(const glm::vec<3, T>& point) const {
        return point.x >= mMin.x && point.x <= mMax.x && point.y >= mMin.y && point.y <= mMax.y && point.z >= mMin.z
            && point.z <= mMax.z;
    }

    /// Whether the two share a point, a face they only touch at included. No for an empty one.
    bool intersects(const Aabb& other) const { return !intersection(other).isEmpty(); }

    /// The part `other` holds as well, empty where they are apart.
    Aabb intersection(const Aabb& other) const { return { glm::max(mMin, other.mMin), glm::min(mMax, other.mMax) }; }

    bool operator==(const Aabb& other) const = default;
};
} // namespace Common
