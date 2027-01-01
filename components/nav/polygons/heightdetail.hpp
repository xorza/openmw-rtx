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

#include <array>
#include <cstdint>
#include <vector>

#include <glm/vec3.hpp>

namespace Nav {
struct OpenField;
class FullLayers;
struct PolygonMesh;

struct DetailSettings {
    /// How far apart heights are taken, in the field's units, or nought for the polygons' corners alone.
    float mSampleDistance = 0.0f;

    /// How far the ground may lie from the detail's, in the field's units.
    float mErrorMost = 0.0f;

    /// How far a polygon's edge may lie from the ground's own, in columns: as far is looked for a height.
    float mEdgeErrorMost = 0.0f;

    /// How far a walker steps up, in voxels: what no walk in such steps joins is another floor.
    std::int32_t mClimb = 0;
};

/// Triangles over each polygon that follow the ground's height, as `TileMesh` stores them.
struct HeightDetail {
    /// The origin of the polygon corners in the detail's coordinates.
    glm::vec3 mOrigin{};

    /// Additional vertices and triangles per polygon, in order.
    std::vector<std::array<std::uint8_t, 2>> mMeshes;

    /// Only vertices after a polygon's own corners, three coordinates each.
    std::vector<float> mVertices;

    /// Four a triangle: its vertices, counted from the polygon's first, and which of its sides are on the polygon's
    /// edge, at two bits a side.
    std::vector<std::uint8_t> mTriangles;
};

/// Uses the exits marked by tracing the contours that produced `mesh`.
HeightDetail addHeightDetail(const PolygonMesh& mesh, const OpenField& field, const DetailSettings& settings);
HeightDetail addHeightDetail(const PolygonMesh& mesh, const FullLayers& layers, const DetailSettings& settings);
} // namespace Nav
