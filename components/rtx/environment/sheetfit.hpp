#pragma once

#include <optional>
#include <span>

#include <glm/vec2.hpp>

namespace Rtx {
/// The straight map from a plane to the sheet laid over it: what a mesh's vertices and its texture
/// coordinates say about how its texture lies.
struct SheetFit {
    /// How far `u` and `v` run for a unit along each axis of the plane.
    glm::dvec2 mAlongU;
    glm::dvec2 mAlongV;

    /// The middle of the vertices and of their coordinates, which the map takes one to the other.
    glm::dvec2 mMiddle;
    glm::dvec2 mMiddleUv;

    /// How far the worst vertex's coordinate lies from the map's answer, in tiles.
    double mWorst = 0.0;

    /// Where on the sheet a point of the plane lands.
    glm::dvec2 at(const glm::dvec2& point) const;
};

/// The least-squares map over every vertex, or nothing where the points lie along one line and say
/// nothing about the other axis. One coordinate a point.
std::optional<SheetFit> fitSheet(std::span<const glm::vec2> points, std::span<const glm::vec2> coords);
} // namespace Rtx
