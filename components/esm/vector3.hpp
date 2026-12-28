#pragma once

#include <glm/vec3.hpp>
#include <osg/Vec3f>

namespace ESM
{
    // format 0, savegames only
    struct Vector3
    {
        float mValues[3];

        Vector3() = default;

        // The record's vector converts from and to glm's and OSG's.
        // NOLINTNEXTLINE(google-explicit-constructor)
        Vector3(const glm::vec3& v)
            : mValues{ v.x, v.y, v.z }
        {
        }

        // NOLINTNEXTLINE(google-explicit-constructor)
        Vector3(const osg::Vec3f& v)
            : mValues{ v.x(), v.y(), v.z() }
        {
        }

        // NOLINTNEXTLINE(google-explicit-constructor)
        operator glm::vec3() const { return glm::vec3(mValues[0], mValues[1], mValues[2]); }

        // NOLINTNEXTLINE(google-explicit-constructor)
        operator osg::Vec3f() const { return osg::Vec3f(mValues[0], mValues[1], mValues[2]); }
    };
}
