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

#include <cstdint>

namespace Nav {
struct OpenField;

struct RegionSettings {
    /// How many columns around the field belong to its neighbours.
    std::int32_t mBorder = 0;

    /// The least ground, in columns, of an island that is kept, one that reaches the border apart.
    std::int32_t mGroundLeast = 0;

    /// Up to how many columns a region is joined to one beside it.
    std::int32_t mJoinedMost = 0;
};

/// Cuts the ground into regions without overlap or holes where it can, by a watershed of how far each place lies from
/// an edge, and gives each place its own. False where the field has more of them than fifteen bits name.
[[nodiscard]] bool cutRegions(OpenField& field, const RegionSettings& settings);
} // namespace Nav
