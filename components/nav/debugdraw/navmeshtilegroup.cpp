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
// What draws the mesh here is altered from Recast's DebugUtils (github.com/recastnavigation/recastnavigation), and not
// the original.

#include "navmeshtilegroup.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <glm/vec3.hpp>
#include <osg/Group>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/nav/graph/graphtile.hpp>
#include <components/nav/graph/tilegraph.hpp>
#include <components/nav/mesh/meshqueries.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/landlinks.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/types/areatype.hpp>

#include "detourdebugdraw.hpp"
#include "navigationcolours.hpp"

namespace Nav {
namespace {
namespace Colours = NavigationColours;

constexpr std::uint32_t sEdge = Colours::pack(0, 48, 64);

std::uint32_t colourOfArea(const std::uint8_t area) {
    switch (area) {
        case AreaType_water:
            return Colours::sWater;
        case AreaType_door:
            return Colours::sDoor;
        case AreaType_pathgrid:
            return Colours::sPathgrid;
        default:
            return Colours::sGround;
    }
}

std::uint32_t getRgbaComponent(const float v, const std::uint32_t base) {
    return static_cast<std::uint32_t>(std::round(v * static_cast<float>(base)));
}

std::uint32_t colourOfHeat(const float heat) {
    constexpr std::uint32_t min = 100;
    constexpr std::uint32_t max = 200;
    if (heat < 0.25f) {
        return Colours::pack(min, min + getRgbaComponent(4 * heat, max - min), max);
    }
    if (heat < 0.5f) {
        return Colours::pack(min, max, min + getRgbaComponent(1 - 4 * (heat - 0.5f), max - min));
    }
    if (heat < 0.75f) {
        return Colours::pack(min + getRgbaComponent(4 * (heat - 0.5f), max - min), max, min);
    }
    return Colours::pack(max, min + getRgbaComponent(1 - 4 * (heat - 0.75f), max - min), min);
}

/// Whether `place` is on the line through `a` and `b`, as seen from above.
bool isOnLine(const glm::vec3& place, const glm::vec3& a, const glm::vec3& b) {
    constexpr float slack = 0.01f;
    const glm::vec3 line = b - a;
    const glm::vec3 way = place - a;
    const float across = line.x * way.z - line.z * way.x;
    return across * across < slack * slack * (line.x * line.x + line.z * line.z);
}

bool isLinked(const GraphTile& tile, const GraphPolygon& polygon, const std::size_t edge) {
    for (std::uint32_t i = polygon.mFirstLink; i != sNoLink; i = tile.getLink(i).mNext) {
        if (tile.getLink(i).mEdge == edge) {
            return true;
        }
    }
    return false;
}

std::uint32_t colourOfEdge(const GraphTile& tile, const GraphPolygon& polygon, const std::size_t edge) {
    if (polygon.mPast[edge] == GraphPolygon::sWall) {
        return Colours::withAlpha(sEdge, 220);
    }
    if (!polygon.isOnBorder(edge)) {
        return Colours::withAlpha(sEdge, 32);
    }
    return isLinked(tile, polygon, edge) ? Colours::withAlpha(Colours::sBorderJoined, 48)
                                         : Colours::withAlpha(Colours::sBorderAlone, 160);
}

std::size_t countGround(const GraphTile& tile) {
    return tile.getPolygons().size() - tile.getConnections().size();
}

void drawGround(DebugDraw& draw, const GraphTile& tile, const std::optional<float> heat) {
    draw.begin(osg::PrimitiveSet::TRIANGLES);
    for (std::uint32_t i = 0; i < countGround(tile); ++i) {
        const std::uint32_t colour = Colours::withAlpha(
            heat.has_value() ? colourOfHeat(*heat) : colourOfArea(tile.getPolygons()[i].mArea), 128
        );
        for (const GraphTriangle& triangle : tile.getTriangles(i)) {
            for (std::size_t j = 0; j < 3; ++j) {
                draw.addVertex(tile.getCorner(i, triangle, j), colour);
            }
        }
    }
    draw.end();
}

/// The edges of the polygons as their triangles have them, which lie on the ground where the polygons' own may not.
void drawEdges(DebugDraw& draw, const GraphTile& tile) {
    draw.begin(osg::PrimitiveSet::LINES);
    for (std::uint32_t i = 0; i < countGround(tile); ++i) {
        const GraphPolygon& polygon = tile.getPolygons()[i];
        for (std::size_t edge = 0; edge < polygon.mCorners; ++edge) {
            const std::uint32_t colour = colourOfEdge(tile, polygon, edge);
            const glm::vec3& a = tile.getCorner(polygon, edge);
            const glm::vec3& b = tile.getCorner(polygon, (edge + 1) % polygon.mCorners);
            for (const GraphTriangle& triangle : tile.getTriangles(i)) {
                for (std::size_t j = 0; j < 3; ++j) {
                    const glm::vec3& from = tile.getCorner(i, triangle, j);
                    const glm::vec3& to = tile.getCorner(i, triangle, (j + 1) % 3);
                    if (triangle.isOutline(j) && isOnLine(from, a, b) && isOnLine(to, a, b)) {
                        draw.addLine(from, to, colour);
                    }
                }
            }
        }
    }
    draw.end();
}

/// Each from where it was asked for to where it meets the ground, with a red ring round an end that meets none. The
/// tile it starts on draws it, or where no tile has ground for that the one its start lies in.
void drawConnections(DebugDraw& draw, const TileGraph& graph, const GraphTile& tile, const BuildSettings& settings) {
    draw.begin(osg::PrimitiveSet::LINES);
    for (std::size_t linked = 0; linked < tile.getConnections().size(); ++linked) {
        const GraphPolygon& polygon = tile.getPolygons()[countGround(tile) + linked];
        const auto& [start, end, area, startTiles, endTiles] = tile.getConnections()[linked];
        const bool isStray = getTilePosition(settings, start) == tile.getPlace()
            && !graph.findLanding(start, end, area, startTiles).has_value();
        if (!isStray && !isLinked(tile, polygon, 0)) {
            continue;
        }
        const std::uint32_t colour = Colours::withAlpha(colourOfArea(area), 220);
        const glm::vec3 ends[]{ start, end };
        for (std::size_t i = 0; i < 2; ++i) {
            draw.addLine(tile.getCorner(polygon, i), ends[i], colour);
            draw.addCircle(
                ends[i] + glm::vec3(0, 0.1f, 0), getLandingReach(tile, area),
                isLinked(tile, polygon, i) ? colour : Colours::withAlpha(Colours::pack(220, 32, 16), 196)
            );
            draw.addLine(ends[i], ends[i] + glm::vec3(0, 0.2f, 0), Colours::withAlpha(sEdge, 196));
        }
        draw.addArc(start, end, 0.25f, 0.6f, colour);
    }
    draw.end();
}

void drawVertices(DebugDraw& draw, const GraphTile& tile) {
    draw.begin(osg::PrimitiveSet::POINTS);
    for (const glm::vec3& vertex : tile.getVertices()) {
        draw.addVertex(vertex, Colours::withAlpha(Colours::pack(0, 0, 0), 196));
    }
    draw.end();
}
} // namespace

osg::ref_ptr<osg::Group> createNavMeshTileGroup(
    const MeshQueries& queries,
    const TilePosition& tile,
    const BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet,
    const std::optional<float> heat
) {
    const std::optional<std::uint32_t> index = queries.getGraph().findAt(tile);
    if (!index.has_value()) {
        return nullptr;
    }
    const GraphTile& drawn = *queries.getGraph().getTile(*index);

    osg::ref_ptr<osg::Group> group(new osg::Group);
    constexpr float shift = 10.0f;
    DebugDraw draw(*group, debugDrawStateSet, osg::Vec3f(0, 0, shift), 1.0f / settings.mRecastScaleFactor);
    drawGround(draw, drawn, heat);
    drawEdges(draw, drawn);
    drawConnections(draw, queries.getGraph(), drawn, settings);
    drawVertices(draw, drawn);
    return group;
}
} // namespace Nav
