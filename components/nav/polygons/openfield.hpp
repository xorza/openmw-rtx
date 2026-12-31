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
#include <cstddef>
#include <cstdint>
#include <vector>

#include "directions.hpp"
#include "solidfield.hpp"

namespace Nav {
/// The open ground over a field's walked spans, one after another as its columns have them.
struct OpenField {
    /// The place of a neighbour that is not there.
    static constexpr std::uint32_t sNone = 0xffffffff;

    /// The solid field's, with a walker's height on top.
    FieldShape mShape;

    /// The first ground of each column, and one past the last of them all.
    std::vector<std::uint32_t> mColumns;

    /// In voxels from the field's bottom.
    std::vector<std::uint16_t> mFloors;

    /// What each may be stepped to from, past each of its sides, or `sNone`.
    std::vector<std::array<std::uint32_t, sDirections>> mNeighbours;
    std::vector<std::uint8_t> mAreas;

    /// The region of each, with nought for none and `sBorderRegion` in one of the border's: `cutRegions` gives them.
    std::vector<std::uint16_t> mRegions;

    /// The greatest of the regions but for the border's.
    std::uint16_t mLastRegion = 0;

    /// How many columns of border the regions were cut with.
    std::int32_t mBorder = 0;

    static constexpr std::uint16_t sBorderRegion = 0x8000;

    std::size_t getCount() const { return mAreas.size(); }
};

/// A walker as its ground is opened, in voxels.
struct WalkerShape {
    std::int32_t mHeight = 0;

    /// How far up or down it steps.
    std::int32_t mClimb = 0;
};

/// The ground of `solid` that `walker` can stand on, with what joins it: two floors a step apart, with its height over
/// both. None of the field's outermost columns.
OpenField openGround(const SolidField& solid, const WalkerShape& walker);

/// Shuts the ground within `radius` columns of a brink or a wall.
void erode(OpenField& field, std::int32_t radius);

/// Brings each of `distances` down to its least by way of a neighbour, 2 on for a side and 3 for a corner.
void spreadDistances(const OpenField& field, std::vector<std::uint16_t>& distances);
} // namespace Nav
