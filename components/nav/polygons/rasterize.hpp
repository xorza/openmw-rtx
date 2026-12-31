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
#include <span>

#include <glm/vec3.hpp>

namespace Nav {
class SolidBuilder;

/// Triangles from the field's own origin, the second axis up.
struct TriangleView {
    std::span<const glm::vec3> mCorners;

    /// Three a triangle.
    std::span<const std::int32_t> mIndices;

    /// One a triangle.
    std::span<const std::uint8_t> mAreas;

    TriangleView getFirst(const std::size_t count) const {
        return { .mCorners = mCorners, .mIndices = mIndices.first(3 * count), .mAreas = mAreas.first(count) };
    }

    /// Those that follow the first `count`.
    TriangleView getAfter(const std::size_t count) const {
        return { .mCorners = mCorners, .mIndices = mIndices.subspan(3 * count), .mAreas = mAreas.subspan(count) };
    }
};

/// Makes nought the area of each triangle steeper than `slopeMost` degrees.
void clearSteep(
    std::span<const glm::vec3> corners,
    std::span<const std::int32_t> indices,
    float slopeMost,
    std::span<std::uint8_t> areas
);

/// Fills the voxels each of `triangles` passes through, as `SolidBuilder::add` does with `climb`. `into` is no more
/// than `SolidField::sHeightMost` voxels tall.
void rasterize(const TriangleView& triangles, std::int32_t climb, SolidBuilder& into);
} // namespace Nav
