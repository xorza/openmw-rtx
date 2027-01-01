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
#include <vector>

namespace Nav {
struct OpenField;
class FullLayers;

struct ContourSettings {
    /// A damaged outline need never come back to its start.
    static constexpr std::int32_t sStepsMost = 40000;

    /// How far an edge may lie from the ground's own, in columns.
    float mErrorMost = 0.0f;

    /// The longest edge along what nobody walks, in columns, or nought for any.
    std::int32_t mEdgeMost = 0;
};

/// A corner in columns and rows from the field's border, and in voxels from its bottom.
struct ContourCorner {
    std::int32_t mColumn = 0;
    std::int32_t mHeight = 0;
    std::int32_t mRow = 0;

    /// Whether it stands on the border between two of its regions, where no polygon needs a corner.
    bool mOnBorder = false;
};

/// The outline of a region, or of a hole in it.
struct Contour {
    std::uint16_t mRegion = 0;
    std::uint8_t mArea = 0;
    bool mIsHole = false;

    /// Which of the corners are its own. None once it is part of another.
    std::size_t mFirst = 0;
    std::size_t mCount = 0;
};

struct Contours {
    /// How many columns and rows the field has without its border.
    std::int32_t mAcross = 0;
    std::int32_t mRows = 0;

    /// How wide that is.
    std::int32_t mBorder = 0;
    std::vector<Contour> mContours;
    std::vector<ContourCorner> mCorners;

    std::span<const ContourCorner> getCorners(const Contour& contour) const {
        return std::span(mCorners).subspan(contour.mFirst, contour.mCount);
    }
};

/// Walks around each region of `field`, and leaves of its edge the corners it takes to stay near it. The holes in a
/// region become part of its outline.
Contours traceContours(OpenField& field, const ContourSettings& settings);
/// The border of each layer, in the order the walk around it meets its corners.
Contours traceContours(const FullLayers& layers);
} // namespace Nav
