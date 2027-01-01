#pragma once

#include <osg/Vec3f>

#include "areatype.hpp"

namespace Nav {
/// A way from one place to another that the ground does not show, a door's or a pathgrid's: in the game's units, and
/// one way.
struct Link {
    osg::Vec3f mStart;
    osg::Vec3f mEnd;
    AreaType mArea = AreaType_null;

    bool operator==(const Link&) const = default;
};
} // namespace Nav
