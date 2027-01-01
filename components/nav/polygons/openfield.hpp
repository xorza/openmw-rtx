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

#include <components/common/bytes/bytebuffer.hpp>

#include "directions.hpp"
#include "solidfield.hpp"

namespace Nav {
/// The open ground over a field's walked spans, one after another as its columns have them.
struct OpenField {
    /// The place of a neighbour that is not there.
    static constexpr std::uint32_t sNone = 0xffffffff;

    /// The solid field's, with a walker's height on top and a border of its own.
    FieldShape mShape;

    /// The first ground of each column, and one past the last of them all.
    std::vector<std::uint32_t, DefaultInitAllocator<std::uint32_t>> mColumns;

    /// In voxels from the field's bottom.
    std::vector<std::int32_t, DefaultInitAllocator<std::int32_t>> mFloors;

    /// What each may be stepped to from, past each of its sides, or `sNone`. What is there has this one on the side
    /// across.
    using Neighbours = std::array<std::uint32_t, sDirections>;
    std::vector<Neighbours, DefaultInitAllocator<Neighbours>> mNeighbours;
    std::vector<std::uint8_t, DefaultInitAllocator<std::uint8_t>> mAreas;

    /// The region of each, with nought for none and `sBorderRegion` in one of the border's: `cutRegions` gives them.
    std::vector<std::uint16_t> mRegions;

    /// Region cutting marks possible boundaries. Tracing sets the direction bits and keeps the
    /// exits to other ground for height sampling after the directions have been walked.
    static constexpr std::uint8_t sSides = (1u << sDirections) - 1;
    static constexpr std::uint8_t sHasExit = 1u << sDirections;
    static constexpr std::uint8_t sCheckSides = 2u << sDirections;
    std::vector<std::uint8_t> mEdges;

    /// The greatest of the regions but for the border's.
    std::uint16_t mLastRegion = 0;

    static constexpr std::uint16_t sBorderRegion = 0x8000;

    std::size_t getCount() const { return mAreas.size(); }
};

/// A walker as its ground is opened, in voxels.
struct WalkerShape {
    std::int32_t mHeight = 0;
    std::int32_t mRadius = 0;

    /// How far up or down it steps.
    std::int32_t mClimb = 0;

    /// How many columns of border its tile needs, no more than the solid field has.
    std::int32_t mBorder = 0;
};

/// Ground tall enough for `walker`, connected across steps and eroded by its radius.
void openGround(const SolidField& solid, const WalkerShape& walker, OpenField& open);
} // namespace Nav
