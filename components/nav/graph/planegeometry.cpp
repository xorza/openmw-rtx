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

#include "planegeometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace Nav {
NearestOnSegment getNearestOnSegment(const osg::Vec3f& place, const osg::Vec3f& a, const osg::Vec3f& b) {
    const float alongX = b.x() - a.x();
    const float alongZ = b.z() - a.z();
    const float lengthSquared = alongX * alongX + alongZ * alongZ;
    float share = alongX * (place.x() - a.x()) + alongZ * (place.z() - a.z());
    if (lengthSquared > 0) {
        share /= lengthSquared;
    }
    share = std::clamp(share, 0.0f, 1.0f);
    const float x = a.x() + share * alongX - place.x();
    const float z = a.z() + share * alongZ - place.z();
    return { .mShare = share, .mDistanceSquared = x * x + z * z };
}

std::optional<float> getCrossing(const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c, const osg::Vec3f& d) {
    const float across = cross(b - a, d - c);
    if (std::abs(across) < 1e-6f) {
        return std::nullopt;
    }
    return cross(b - a, a - c) / across;
}

bool isInside(const osg::Vec3f& place, const std::span<const osg::Vec3f> polygon) {
    bool inside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const osg::Vec3f& a = polygon[i];
        const osg::Vec3f& b = polygon[j];
        if ((a.z() > place.z()) != (b.z() > place.z())
            && place.x() < (b.x() - a.x()) * (place.z() - a.z()) / (b.z() - a.z()) + a.x()) {
            inside = !inside;
        }
    }
    return inside;
}

std::optional<float> getHeight(const osg::Vec3f& place, const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c) {
    const osg::Vec3f toC = c - a;
    const osg::Vec3f toB = b - a;
    const osg::Vec3f toPlace = place - a;
    float whole = cross(toB, toC);
    if (std::abs(whole) < 1e-6f) {
        return std::nullopt;
    }
    float ofC = cross(toB, toPlace);
    float ofB = cross(toPlace, toC);
    if (whole < 0) {
        whole = -whole;
        ofC = -ofC;
        ofB = -ofB;
    }
    if (ofC < 0 || ofB < 0 || ofC + ofB > whole) {
        return std::nullopt;
    }
    return a.y() + (toC.y() * ofC + toB.y() * ofB) / whole;
}

std::optional<Exit> findExit(const osg::Vec3f& from, const osg::Vec3f& to, const std::span<const osg::Vec3f> polygon) {
    const osg::Vec3f way = to - from;
    float enters = 0;
    Exit exit;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const osg::Vec3f edge = polygon[i] - polygon[j];
        const float beside = cross(edge, from - polygon[j]);
        const float towards = cross(way, edge);
        if (std::abs(towards) < 1e-6f) {
            if (beside < 0) {
                return std::nullopt;
            }
            continue;
        }
        const float share = beside / towards;
        if (towards < 0) {
            enters = std::max(enters, share);
        } else if (share < exit.mShare) {
            exit = { .mShare = share, .mEdge = j };
        }
        if (enters > exit.mShare) {
            return std::nullopt;
        }
    }
    return exit;
}

osg::Vec3f getPlaceIn(const std::span<const osg::Vec3f> polygon, const float a, const float b) {
    // Graphics Gems: a triangle of the fan about the first corner by its share of the area, and a place in it.
    float whole = 0;
    for (std::size_t i = 2; i < polygon.size(); ++i) {
        whole += std::max(0.001f, getSignedArea(polygon[0], polygon[i - 1], polygon[i]));
    }
    const float wanted = a * whole;
    float before = 0;
    float along = 1;
    std::size_t triangle = polygon.size() - 1;
    for (std::size_t i = 2; i < polygon.size(); ++i) {
        const float area = getSignedArea(polygon[0], polygon[i - 1], polygon[i]);
        if (wanted >= before && wanted < before + area) {
            along = (wanted - before) / area;
            triangle = i;
            break;
        }
        before += area;
    }
    const float out = std::sqrt(b);
    return polygon[0] * (1 - out) + polygon[triangle - 1] * ((1 - along) * out) + polygon[triangle] * (along * out);
}
} // namespace Nav
