#pragma once

#include <osg/Vec3f>

namespace Nav {
struct Bounds {
    osg::Vec3f mMin;
    osg::Vec3f mMax;
};

inline bool isEmpty(const Bounds& value) {
    return value.mMin == value.mMax;
}
} // namespace Nav
