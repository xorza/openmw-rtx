#include "gathergeometry.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/recastmesh.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebounds.hpp>
#include <components/nav/types/areatype.hpp>

#include "recastmeshbuilder.hpp"

namespace Nav {
namespace {
void addMesh(const Mesh& mesh, const osg::Vec3f& corner, std::vector<GroundTriangle>& triangles) {
    const std::vector<std::int32_t>& indices = mesh.getIndices();
    const std::vector<float>& vertices = mesh.getVertices();
    for (std::size_t i = 0; i < mesh.getTrianglesCount(); ++i) {
        GroundTriangle triangle{ .mArea = mesh.getAreaTypes()[i], .mVertices = {} };
        for (std::size_t j = 0; j < 3; ++j) {
            const std::size_t at = 3 * static_cast<std::size_t>(indices[3 * i + j]);
            triangle.mVertices[j] = osg::Vec3f(vertices[at], vertices[at + 1], vertices[at + 2]) - corner;
        }
        triangles.push_back(triangle);
    }
}
} // namespace

TileGeometry gatherGeometry(const RecastMesh& recastMesh, const TilePosition& position, const BuildSettings& settings) {
    const float side = getRealTileSize(settings);
    const osg::Vec2f corner(static_cast<float>(position.x()) * side, static_cast<float>(position.y()) * side);
    const TileBounds bounds = makeRealTileBoundsWithBorder(settings, position);

    std::vector<GroundTriangle> triangles;
    addMesh(recastMesh.getMesh(), osg::Vec3f(corner, 0.0f), triangles);
    for (const Heightfield& heightfield : recastMesh.getHeightfields()) {
        addMesh(makeMesh(heightfield), osg::Vec3f(corner, 0.0f), triangles);
    }
    for (const FlatHeightfield& flat : recastMesh.getFlatHeightfields()) {
        const std::optional<TileBounds> part
            = getIntersection(bounds, maxCellTileBounds(flat.mCellPosition, flat.mCellSize));
        if (!part.has_value()) {
            continue;
        }
        const osg::Vec2f min = part->mMin - corner;
        const osg::Vec2f max = part->mMax - corner;
        const osg::Vec3f low(min, flat.mHeight);
        const osg::Vec3f high(max, flat.mHeight);
        const osg::Vec3f left(min.x(), max.y(), flat.mHeight);
        const osg::Vec3f right(max.x(), min.y(), flat.mHeight);
        triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, left, high } });
        triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, high, right } });
    }

    std::vector<WaterPlane> water;
    for (const CellWater& cell : recastMesh.getWater()) {
        const std::optional<TileBounds> part
            = getIntersection(bounds, maxCellTileBounds(cell.mCellPosition, cell.mWater.mCellSize));
        if (part.has_value()) {
            water.push_back({ .mMin = part->mMin - corner, .mMax = part->mMax - corner, .mLevel = cell.mWater.mLevel });
        }
    }
    return makeTileGeometry(std::move(triangles), std::move(water), recastMesh.holdsMoved());
}
} // namespace Nav
