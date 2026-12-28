#pragma once

#include <glm/gtc/quaternion.hpp>
#include <osg/Quat>

namespace ESM
{
    // format 0, savegames only
    struct Quaternion
    {
        // w, x, y, z
        float mValues[4];

        Quaternion() = default;

        // glm's quaternion converts to the record's.
        // NOLINTNEXTLINE(google-explicit-constructor)
        Quaternion(const glm::quat& q)
            : mValues{ q.w, q.x, q.y, q.z }
        {
        }

        // OSG's quaternion converts to the record's.
        // NOLINTNEXTLINE(google-explicit-constructor)
        Quaternion(const osg::Quat& q)
            : mValues{
                static_cast<float>(q.w()),
                static_cast<float>(q.x()),
                static_cast<float>(q.y()),
                static_cast<float>(q.z()),
            }
        {
        }

        // The record's quaternion converts to glm's.
        // NOLINTNEXTLINE(google-explicit-constructor)
        operator glm::quat() const { return glm::quat(mValues[0], mValues[1], mValues[2], mValues[3]); }

        // The record's quaternion converts to OSG's.
        // NOLINTNEXTLINE(google-explicit-constructor)
        operator osg::Quat() const { return osg::Quat(mValues[1], mValues[2], mValues[3], mValues[0]); }
    };
}
