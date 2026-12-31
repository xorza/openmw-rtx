#pragma once

#include <cmath>
#include <type_traits>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

namespace Common {
/// Squared length, the glm counterpart of osg's length2(). glm's own lives in the experimental gtx/norm.
template <glm::length_t L, typename T, glm::qualifier Q>
T length2(const glm::vec<L, T, Q>& value) {
    if constexpr (std::is_floating_point_v<T>) {
        return glm::dot(value, value);
    } else {
        // glm::dot rejects integer vectors.
        T result = 0;
        for (glm::length_t i = 0; i < L; ++i) {
            result += value[i] * value[i];
        }
        return result;
    }
}

/// Squared distance between two points.
template <glm::length_t L, typename T, glm::qualifier Q>
T distance2(const glm::vec<L, T, Q>& a, const glm::vec<L, T, Q>& b) {
    return length2(b - a);
}

/// Whether every component of `value` is a finite number, which what content or a script gives may not be.
template <glm::length_t L, typename T, glm::qualifier Q>
bool isFinite(const glm::vec<L, T, Q>& value) {
    for (glm::length_t i = 0; i < L; ++i) {
        if (!std::isfinite(value[i])) {
            return false;
        }
    }
    return true;
}

/// Whether every element of `value` is a finite number.
template <glm::length_t C, glm::length_t R, typename T, glm::qualifier Q>
bool isFinite(const glm::mat<C, R, T, Q>& value) {
    for (glm::length_t i = 0; i < C; ++i) {
        if (!isFinite(value[i])) {
            return false;
        }
    }
    return true;
}

/// Normalizes \a value in place and returns its previous length, like osg's Vec*::normalize. A zero
/// vector is left unchanged, where glm::normalize would give NaN.
template <glm::length_t L, typename T, glm::qualifier Q>
T normalizeInPlace(glm::vec<L, T, Q>& value) {
    const T norm = glm::length(value);
    if (norm > T(0)) {
        value *= T(1) / norm;
    }
    return norm;
}

/// A point through an affine matrix. Summed from left to right, as OSG does: glm's own product adds in pairs, which
/// rounds otherwise in the last place.
template <class T>
glm::vec<3, T> transformPoint(const glm::mat<4, 4, T>& matrix, const glm::vec<3, T>& point) {
    return glm::vec<3, T>(matrix[0]) * point.x + glm::vec<3, T>(matrix[1]) * point.y
        + glm::vec<3, T>(matrix[2]) * point.z + glm::vec<3, T>(matrix[3]);
}

template <class T>
constexpr T square(T value) {
    return value * value;
}

/// -1 for negative values, 1 otherwise (including 0), like osg::sign. glm::sign returns 0 for 0.
template <class T>
constexpr T sign(T value) {
    return value < T(0) ? T(-1) : T(1);
}

/// The shortest rotation taking direction \a from to direction \a to, like osg::Quat::makeRotate(from, to).
/// Neither argument needs to be normalized. For opposite directions it turns by pi about an axis
/// perpendicular to \a from, chosen as osg does. A zero vector has no direction and gives no rotation, where
/// osg gives NaN.
inline glm::quat makeRotation(const glm::vec3& from, const glm::vec3& to) {
    glm::dvec3 source(from);
    glm::dvec3 target(to);

    const double fromLength2 = length2(source);
    const double toLength2 = length2(target);
    if (fromLength2 == 0.0 || toLength2 == 0.0) {
        return glm::identity<glm::quat>();
    }

    double fromLength = 1.0;
    if (fromLength2 < 1.0 - 1e-7 || fromLength2 > 1.0 + 1e-7) {
        fromLength = std::sqrt(fromLength2);
        source /= fromLength;
    }

    if (toLength2 < 1.0 - 1e-7 || toLength2 > 1.0 + 1e-7) {
        const double toLength
            = toLength2 > fromLength2 - 1e-7 && toLength2 < fromLength2 + 1e-7 ? fromLength : std::sqrt(toLength2);
        target /= toLength;
    }

    const double dotProductPlus1 = 1.0 + glm::dot(source, target);
    if (dotProductPlus1 < 1e-7) {
        if (std::abs(source.x) < 0.6) {
            const double norm = std::sqrt(1.0 - source.x * source.x);
            return glm::quat(glm::dquat(0.0, 0.0, source.z / norm, -source.y / norm));
        }
        if (std::abs(source.y) < 0.6) {
            const double norm = std::sqrt(1.0 - source.y * source.y);
            return glm::quat(glm::dquat(0.0, -source.z / norm, 0.0, source.x / norm));
        }
        const double norm = std::sqrt(1.0 - source.z * source.z);
        return glm::quat(glm::dquat(0.0, source.y / norm, -source.x / norm, 0.0));
    }

    const double s = std::sqrt(0.5 * dotProductPlus1);
    const glm::dvec3 axis = glm::cross(source, target / (2.0 * s));
    return glm::quat(glm::dquat(s, axis.x, axis.y, axis.z));
}

inline glm::vec3 getVectorToLine(const glm::vec3& position, const glm::vec3& a, const glm::vec3& b) {
    glm::vec3 direction = b - a;
    normalizeInPlace(direction);
    return glm::cross(position - a, direction);
}
} // namespace Common
