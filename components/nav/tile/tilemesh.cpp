#include "tilemesh.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <utility>

#include <DetourNavMesh.h>

#include <components/nav/types/areatype.hpp>

namespace Nav {
namespace {
static_assert(std::endian::native == std::endian::little, "a tile is stored as it stands in memory");
static_assert(TileMesh::sPolygonVertices == DT_VERTS_PER_POLYGON);

struct Header {
    float mMinHeight = 0.0f;
    float mMaxHeight = 0.0f;
    std::uint32_t mVertices = 0;
    std::uint32_t mPolygons = 0;
    std::uint32_t mDetailVertices = 0;
    std::uint32_t mDetailTriangles = 0;
};

static_assert(sizeof(Header) == 6 * sizeof(std::uint32_t));

constexpr std::size_t sDetailMeshSize = 4;
constexpr std::size_t sDetailTriangleSize = 4;
constexpr std::size_t sPolygonSize = 2 * TileMesh::sPolygonVertices;

/// What marks an edge that is no neighbour's (`rcPolyMesh::polys`): on the tile's border with the side in the low
/// bits, or a wall where all of them are set.
constexpr std::uint16_t sBorder = 0x8000;
constexpr std::uint16_t sSides = 4;
constexpr std::uint16_t sWall = 0xffff;

/// Where each array stands in the block. The widest elements come first, so each stands aligned with nothing between.
struct Layout {
    std::size_t mDetailMeshes;
    std::size_t mDetailVertices;
    std::size_t mVertices;
    std::size_t mPolygons;
    std::size_t mAreas;
    std::size_t mDetailTriangles;
    std::size_t mSize;
};

/// Of 32-bit counts, so nothing here passes a `std::size_t`.
Layout makeLayout(const Header& header) {
    static_assert(sizeof(std::size_t) == sizeof(std::uint64_t));
    Layout layout{};
    layout.mDetailMeshes = sizeof(Header);
    layout.mDetailVertices = layout.mDetailMeshes + header.mPolygons * sDetailMeshSize * sizeof(std::uint32_t);
    layout.mVertices = layout.mDetailVertices + std::size_t{ header.mDetailVertices } * 3 * sizeof(float);
    layout.mPolygons = layout.mVertices + std::size_t{ header.mVertices } * 3 * sizeof(std::uint16_t);
    layout.mAreas = layout.mPolygons + header.mPolygons * sPolygonSize * sizeof(std::uint16_t);
    layout.mDetailTriangles = layout.mAreas + header.mPolygons;
    layout.mSize = layout.mDetailTriangles + header.mDetailTriangles * sDetailTriangleSize;
    return layout;
}

Header readHeader(const std::span<const std::byte> bytes) {
    assert(bytes.size() >= sizeof(Header));
    Header header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    return header;
}

template <class T>
std::span<const T> spanAt(const std::span<const std::byte> bytes, const std::size_t begin, const std::size_t end) {
    assert(begin % alignof(T) == 0);
    return { reinterpret_cast<const T*>(bytes.data() + begin), (end - begin) / sizeof(T) };
}

template <class T>
void write(Misc::ByteBuffer& bytes, const std::size_t at, const std::span<const T> values) {
    if (!values.empty()) {
        std::memcpy(bytes.data() + at, values.data(), values.size_bytes());
    }
}

std::size_t countCorners(const std::span<const std::uint16_t> polygon) {
    const auto corners = polygon.first(TileMesh::sPolygonVertices);
    return static_cast<std::size_t>(std::ranges::find(corners, TileMesh::sNoVertex) - corners.begin());
}

bool isArea(const std::uint8_t area) {
    switch (area) {
        case AreaType_water:
        case AreaType_door:
        case AreaType_pathgrid:
        case AreaType_ground:
            return true;
        default:
            return false;
    }
}

bool isPolygonSound(
    const std::span<const std::uint16_t> polygon,
    const std::size_t corners,
    const std::size_t vertexCount,
    const std::size_t polygonCount
) {
    if (corners < 3) {
        return false;
    }
    const auto past = polygon.subspan(TileMesh::sPolygonVertices);
    for (std::size_t i = 0; i < TileMesh::sPolygonVertices; ++i) {
        if (i >= corners) {
            if (polygon[i] != TileMesh::sNoVertex) {
                return false;
            }
            continue;
        }
        const bool isWall = past[i] == sWall;
        const bool isBorder = past[i] >= sBorder && past[i] < sBorder + sSides;
        if (polygon[i] >= vertexCount || (!isWall && !isBorder && past[i] >= polygonCount)) {
            return false;
        }
    }
    return true;
}

bool isSound(const TileMeshView& view) {
    if (!std::isfinite(view.mMinHeight) || !std::isfinite(view.mMaxHeight) || view.mMinHeight > view.mMaxHeight) {
        return false;
    }
    const std::size_t polygonCount = view.mAreas.size();
    const std::size_t vertexCount = view.mVertices.size() / 3;
    const std::size_t detailVertexCount = view.mDetailVertices.size() / 3;
    const std::size_t detailTriangleCount = view.mDetailTriangles.size() / sDetailTriangleSize;
    if (polygonCount == 0) {
        return vertexCount == 0 && detailVertexCount == 0 && detailTriangleCount == 0;
    }
    if (polygonCount > TileMesh::sPolygonsMost || vertexCount >= TileMesh::sNoVertex) {
        return false;
    }
    if (!std::ranges::all_of(view.mAreas, isArea)
        || !std::ranges::all_of(view.mDetailVertices, [](const float value) { return std::isfinite(value); })) {
        return false;
    }

    // Detour counts what the polygons add to their own corners in 16 bits, and each one's in 8.
    std::size_t added = 0;
    for (std::size_t i = 0; i < polygonCount; ++i) {
        const auto polygon = view.mPolygons.subspan(i * sPolygonSize, sPolygonSize);
        const std::size_t corners = countCorners(polygon);
        if (!isPolygonSound(polygon, corners, vertexCount, polygonCount)) {
            return false;
        }

        const auto detail = view.mDetailMeshes.subspan(i * sDetailMeshSize, sDetailMeshSize);
        const std::size_t vertices = detail[1];
        const std::size_t triangles = detail[3];
        if (vertices < corners || vertices - corners > std::numeric_limits<std::uint8_t>::max()
            || triangles > std::numeric_limits<std::uint8_t>::max() || detail[0] + vertices > detailVertexCount
            || detail[2] + triangles > detailTriangleCount) {
            return false;
        }
        added += vertices - corners;
        for (std::size_t j = 0; j < triangles; ++j) {
            const auto triangle = view.mDetailTriangles.subspan((detail[2] + j) * sDetailTriangleSize, 3);
            if (std::ranges::any_of(triangle, [&](const std::uint8_t corner) { return corner >= vertices; })) {
                return false;
            }
        }
    }
    return added <= std::numeric_limits<std::uint16_t>::max();
}
} // namespace

TileMesh::TileMesh()
    : TileMesh(TileMeshView{}) {}

TileMesh::TileMesh(const TileMeshView& view) {
    const Header header{ .mMinHeight = view.mMinHeight,
        .mMaxHeight = view.mMaxHeight,
        .mVertices = static_cast<std::uint32_t>(view.mVertices.size() / 3),
        .mPolygons = static_cast<std::uint32_t>(view.mAreas.size()),
        .mDetailVertices = static_cast<std::uint32_t>(view.mDetailVertices.size() / 3),
        .mDetailTriangles = static_cast<std::uint32_t>(view.mDetailTriangles.size() / sDetailTriangleSize) };
    assert(view.mPolygons.size() == view.mAreas.size() * sPolygonSize);
    assert(view.mDetailMeshes.size() == view.mAreas.size() * sDetailMeshSize);
    assert(isSound(view));

    const Layout layout = makeLayout(header);
    mBytes.resize(layout.mSize);
    std::memcpy(mBytes.data(), &header, sizeof(header));
    write(mBytes, layout.mDetailMeshes, view.mDetailMeshes);
    write(mBytes, layout.mDetailVertices, view.mDetailVertices);
    write(mBytes, layout.mVertices, view.mVertices);
    write(mBytes, layout.mPolygons, view.mPolygons);
    write(mBytes, layout.mAreas, view.mAreas);
    write(mBytes, layout.mDetailTriangles, view.mDetailTriangles);
}

TileMesh::TileMesh(Unchecked, Misc::ByteBuffer bytes)
    : mBytes(std::move(bytes)) {}

std::optional<TileMesh> TileMesh::parse(Misc::ByteBuffer bytes) {
    if (bytes.size() < sizeof(Header) || makeLayout(readHeader(bytes)).mSize != bytes.size()) {
        return std::nullopt;
    }
    TileMesh mesh(Unchecked{}, std::move(bytes));
    if (!isSound(mesh.view())) {
        return std::nullopt;
    }
    return mesh;
}

TileMeshView TileMesh::view() const {
    const Header header = readHeader(mBytes);
    const Layout layout = makeLayout(header);
    return TileMeshView{ .mMinHeight = header.mMinHeight,
        .mMaxHeight = header.mMaxHeight,
        .mDetailMeshes = spanAt<std::uint32_t>(mBytes, layout.mDetailMeshes, layout.mDetailVertices),
        .mDetailVertices = spanAt<float>(mBytes, layout.mDetailVertices, layout.mVertices),
        .mVertices = spanAt<std::uint16_t>(mBytes, layout.mVertices, layout.mPolygons),
        .mPolygons = spanAt<std::uint16_t>(mBytes, layout.mPolygons, layout.mAreas),
        .mAreas = spanAt<std::uint8_t>(mBytes, layout.mAreas, layout.mDetailTriangles),
        .mDetailTriangles = spanAt<std::uint8_t>(mBytes, layout.mDetailTriangles, layout.mSize) };
}
} // namespace Nav
