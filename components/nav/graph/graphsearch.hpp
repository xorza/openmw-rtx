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

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

#include "polygonref.hpp"
#include "searchnodes.hpp"

namespace Nav {
class GraphTile;
class SearchFilter;
class TileGraph;
struct GraphLink;
struct GraphPolygon;

struct GraphPlace {
    PolygonRef mPolygon = PolygonRef::None;
    glm::vec3 mPlace;
};

/// What a graph is asked, and the memory of its searches. A polygon handed to it is one it answered, of a graph that
/// has not changed since, and a place is one of the graph's own.
class GraphSearch {
public:
    /// Of `graph`, which outlives this. A search looks at `nodesMost` polygons at the most, no more than 65,535.
    GraphSearch(const TileGraph& graph, std::size_t nodesMost);

    /// The place nearest to `place` on a polygon `filter` opens, no further off than `reach`. None where there is none,
    /// or `place` or `reach` is not finite.
    std::optional<GraphPlace> findNearest(
        const glm::vec3& place,
        const glm::vec3& reach,
        const SearchFilter& filter
    ) const;

    /// The place on `polygon` nearest to `place`.
    glm::vec3 getNearestOn(PolygonRef polygon, const glm::vec3& place) const;

    std::uint8_t getArea(PolygonRef polygon) const;

    /// Fills `path` with the polygons from `from` as near to `to` as the search gets. The last is `to`'s where the
    /// search got there.
    void findPath(
        const GraphPlace& from,
        const GraphPlace& to,
        const SearchFilter& filter,
        std::vector<PolygonRef>& path
    );

    /// Fills `corners` with those of the shortest way over `path`, which `findPath` answered: where it starts, where it
    /// turns, where the area under it changes and where it ends.
    void findCorners(
        const glm::vec3& from,
        const glm::vec3& to,
        std::span<const PolygonRef> path,
        std::vector<glm::vec3>& corners
    ) const;

    /// The place nearest to `to` on the last polygon a straight line there gets to. It crosses no more of them than a
    /// search looks at. None where `to` is not finite.
    std::optional<glm::vec3> raycast(const GraphPlace& from, const glm::vec3& to, const SearchFilter& filter) const;

    /// A place on one of the polygons that are joined to `around` within `radius` of it, any as likely as another. None
    /// where `radius` is below nought or not finite. `random` answers from nought to one.
    std::optional<glm::vec3> findRandomNear(
        const GraphPlace& around,
        float radius,
        const SearchFilter& filter,
        float (*random)()
    );

    /// How many polygons the last search looked at.
    std::size_t countNodes() const { return mNodes.getCount(); }

private:
    /// What two polygons share, as seen from the first.
    struct Portal {
        glm::vec3 mLeft;
        glm::vec3 mRight;
    };

    const TileGraph& mGraph;
    SearchNodes mNodes;

    const GraphPolygon& getPolygon(PolygonRef polygon) const;

    /// The first link from one polygon to another it has one to.
    const GraphLink& getLink(PolygonRef from, PolygonRef to) const;

    /// What `link` joins of its edge.
    static Portal getShare(const GraphTile& tile, const GraphPolygon& polygon, const GraphLink& link);

    /// From one end to the other of all they share: two polygons may meet over several edges of a tile's border, which
    /// lie in one line.
    Portal getPortal(PolygonRef from, PolygonRef to) const;

    /// `place`, or the nearest on the outline of `polygon` where it is not over that.
    glm::vec3 clampTo(PolygonRef polygon, const glm::vec3& place) const;
};
} // namespace Nav
