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
// This is an altered version of Recast (github.com/recastnavigation/recastnavigation), and not the original.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Nav {
struct Contours;

/// Convex polygons with their corners in common, and what lies past each edge, as `TileMesh` stores them.
struct PolygonMesh {
    /// How many corners a polygon has room for.
    static constexpr std::size_t sCornersMost = 6;

    /// How many numbers a polygon takes: its corners, then its neighbours.
    static constexpr std::size_t sPolygonSize = 2 * sCornersMost;

    /// The place of a corner or a neighbour a polygon has not.
    static constexpr std::uint16_t sNone = 0xffff;

    /// In a neighbour's place, that the edge is on the tile's own, whose side the low bits name.
    static constexpr std::uint16_t sTileEdge = 0x8000;

    /// Three a corner: its column, its height and its row, from the field's border and bottom.
    std::vector<std::uint16_t> mVertices;
    std::vector<std::uint16_t> mPolygons;

    /// The region of each polygon, or nought for one of several.
    std::vector<std::uint16_t> mRegions;
    std::vector<std::uint8_t> mAreas;

    std::size_t getPolygonCount() const { return mAreas.size(); }

    /// The corners of a polygon, but for the places it leaves empty.
    std::span<const std::uint16_t> getCorners(std::size_t polygon) const;
};

/// Cuts the ground inside `contours` into polygons of up to `cornersMost` corners. None where the contours have more
/// corners than sixteen bits name.
std::optional<PolygonMesh> buildPolygonMesh(const Contours& contours, std::size_t cornersMost);
} // namespace Nav
