// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// This is an altered version of Detour (github.com/recastnavigation/recastnavigation), and not the original.

#pragma once

#include <cstddef>
#include <optional>
#include <span>

#include <osg/Vec3f>

namespace Nav {
/// All of it seen from above, along y. A height is carried along where a place is answered, and read by none.

inline float cross(const osg::Vec3f& a, const osg::Vec3f& b) {
    return a.z() * b.x() - a.x() * b.z();
}

/// Twice the area of a triangle, above nought where `c` lies to the left of the line from `a` to `b`.
inline float getSignedArea(const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c) {
    return cross(b - a, c - a);
}

inline osg::Vec3f mix(const osg::Vec3f& a, const osg::Vec3f& b, const float share) {
    return a + (b - a) * share;
}

struct NearestOnSegment {
    /// From nought at the segment's start to one at its end.
    float mShare = 0;
    float mDistanceSquared = 0;
};

NearestOnSegment getNearestOnSegment(const osg::Vec3f& place, const osg::Vec3f& a, const osg::Vec3f& b);

/// How far along the segment from `c` to `d` the line through `a` and `b` meets its line. None where they run along
/// each other.
std::optional<float> getCrossing(const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c, const osg::Vec3f& d);

bool isInside(const osg::Vec3f& place, std::span<const osg::Vec3f> polygon);

/// The height of a triangle at `place`, or none where that is not over it.
std::optional<float> getHeight(const osg::Vec3f& place, const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c);

/// Where a segment leaves a polygon.
struct Exit {
    float mShare = 1;

    /// The corner the edge it leaves by starts at. None where the segment ends inside.
    std::optional<std::size_t> mEdge;
};

/// None where the segment and `polygon`, which bulges everywhere, have no point in common.
std::optional<Exit> findExit(const osg::Vec3f& from, const osg::Vec3f& to, std::span<const osg::Vec3f> polygon);

/// A place in `polygon`, which bulges everywhere: any as likely as another for `a` and `b` any from nought to one.
osg::Vec3f getPlaceIn(std::span<const osg::Vec3f> polygon, float a, float b);
} // namespace Nav
