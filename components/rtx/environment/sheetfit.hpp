#pragma once

#include <optional>
#include <span>

#include <osg/Vec2d>
#include <osg/Vec2f>

namespace Rtx
{
    /// The straight map from a plane to the sheet laid over it: what a mesh's vertices and its texture
    /// coordinates say about how its texture lies.
    struct SheetFit
    {
        /// How far `u` and `v` run for a unit along each axis of the plane.
        osg::Vec2d mAlongU;
        osg::Vec2d mAlongV;

        /// The middle of the vertices and of their coordinates, which the map takes one to the other.
        osg::Vec2d mMiddle;
        osg::Vec2d mMiddleUv;

        /// How far the worst vertex's coordinate lies from the map's answer, in tiles.
        double mWorst = 0.0;

        /// Where on the sheet a point of the plane lands.
        osg::Vec2d at(const osg::Vec2d& point) const;
    };

    /// The least-squares map over every vertex, or nothing where the points lie along one line and say
    /// nothing about the other axis. One coordinate a point.
    std::optional<SheetFit> fitSheet(std::span<const osg::Vec2f> points, std::span<const osg::Vec2f> coords);
}
