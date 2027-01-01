#include "tilemesh.hpp"

#include <algorithm>
#include <array>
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

#include <components/nav/graph/graphtile.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/voxelcorner.hpp>

namespace Nav {
namespace {
static_assert(std::endian::native == std::endian::little, "a tile is stored as it stands in memory");
static_assert(TileMesh::sPolygonVertices == GraphPolygon::sCornersMost);

struct Header {
    float mMinHeight = 0.0f;
    float mMaxHeight = 0.0f;
    float mDetailOffset = 0.0f;
    std::uint16_t mVertices = 0;
    std::uint16_t mPolygons = 0;
    std::uint32_t mDetailVertices = 0;
    std::uint32_t mDetailTriangles = 0;
};

static_assert(sizeof(Header) == 6 * sizeof(std::uint32_t));
static_assert(alignof(Header) == TileBlock::sAlignment);

static_assert(sizeof(VoxelCorner) == 2 * sizeof(std::uint16_t) + sizeof(std::int32_t));
static_assert(sizeof(std::array<std::uint8_t, 2>) == 2);
constexpr std::size_t sDetailTriangleSize = 4;
constexpr std::size_t sPolygonSize = 2 * TileMesh::sPolygonVertices;

/// What marks an edge that is no neighbour's: on the tile's border with the side in the low
/// bits, or a wall where all of them are set.
constexpr std::uint16_t sBorder = 0x8000;
constexpr std::uint16_t sSides = 4;
constexpr std::uint16_t sWall = 0xffff;

/// Where each array stands in the block. The widest elements come first, so each stands aligned with nothing between.
struct Layout {
    std::size_t mDetailVertices;
    std::size_t mVertices;
    std::size_t mPolygons;
    std::size_t mDetailMeshes;
    std::size_t mAreas;
    std::size_t mDetailTriangles;
    std::size_t mSize;
};

/// Of 32-bit counts, so nothing here passes a `std::size_t`.
Layout makeLayout(const Header& header) {
    static_assert(sizeof(std::size_t) == sizeof(std::uint64_t));
    Layout layout{};
    layout.mDetailVertices = sizeof(Header);
    layout.mVertices = layout.mDetailVertices + std::size_t{ header.mDetailVertices } * 3 * sizeof(float);
    layout.mPolygons = layout.mVertices + header.mVertices * sizeof(VoxelCorner);
    layout.mDetailMeshes = layout.mPolygons + header.mPolygons * sPolygonSize * sizeof(std::uint16_t);
    layout.mAreas = layout.mDetailMeshes + header.mPolygons * sizeof(std::array<std::uint8_t, 2>);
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
    // The aligned arrays share the block that owns their bytes.
    return { reinterpret_cast<const T*>(bytes.data() + begin), (end - begin) / sizeof(T) };
}

template <class T>
void write(ByteBuffer& bytes, const std::size_t at, const std::span<const T> values) {
    if (!values.empty()) {
        std::memcpy(bytes.data() + at, values.data(), values.size_bytes());
    }
}

std::size_t countCorners(const std::span<const std::uint16_t> polygon) {
    const auto corners = polygon.first(TileMesh::sPolygonVertices);
    return static_cast<std::size_t>(std::ranges::find(corners, TileMesh::sNoVertex) - corners.begin());
}

bool isArea(const std::uint8_t area) {
    return getFlags(static_cast<AreaType>(area)) != Flag_none;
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
    if (!std::isfinite(view.mMinHeight) || !std::isfinite(view.mMaxHeight) || view.mMinHeight > view.mMaxHeight
        || !std::isfinite(view.mDetailOffset)) {
        return false;
    }
    const std::size_t polygonCount = view.mAreas.size();
    const std::size_t vertexCount = view.mVertices.size();
    const std::size_t detailVertexCount = view.mDetailVertices.size() / 3;
    const std::size_t detailTriangleCount = view.mDetailTriangles.size() / sDetailTriangleSize;
    if (polygonCount == 0) {
        return vertexCount == 0 && detailVertexCount == 0 && detailTriangleCount == 0;
    }
    if (polygonCount > TileMesh::sPolygonsMost || vertexCount >= TileMesh::sNoVertex
        || detailVertexCount > std::numeric_limits<std::uint16_t>::max()) {
        return false;
    }
    if (!std::ranges::all_of(view.mAreas, isArea)
        || !std::ranges::all_of(view.mDetailVertices, [](const float value) { return std::isfinite(value); })) {
        return false;
    }

    std::size_t added = 0;
    std::size_t firstTriangle = 0;
    for (std::size_t i = 0; i < polygonCount; ++i) {
        const auto polygon = view.mPolygons.subspan(i * sPolygonSize, sPolygonSize);
        const std::size_t corners = countCorners(polygon);
        if (!isPolygonSound(polygon, corners, vertexCount, polygonCount)) {
            return false;
        }

        const auto [extra, triangles] = view.mDetailMeshes[i];
        const std::size_t vertices = corners + extra;
        if (vertices > std::size_t{ 1 } + std::numeric_limits<std::uint8_t>::max()
            || firstTriangle + triangles > detailTriangleCount) {
            return false;
        }
        added += extra;
        for (std::size_t j = 0; j < triangles; ++j) {
            const auto triangle = view.mDetailTriangles.subspan((firstTriangle + j) * sDetailTriangleSize, 3);
            if (std::ranges::any_of(triangle, [&](const std::uint8_t corner) { return corner >= vertices; })) {
                return false;
            }
        }
        firstTriangle += triangles;
    }
    return added == detailVertexCount && firstTriangle == detailTriangleCount;
}
} // namespace

TileMesh::TileMesh()
    : TileMesh(TileMeshView{}) {}

TileMesh::TileMesh(const TileMeshView& view) {
    assert(view.mPolygons.size() == view.mAreas.size() * sPolygonSize);
    assert(view.mDetailMeshes.size() == view.mAreas.size());
    assert(view.mDetailVertices.size() % 3 == 0);
    assert(view.mDetailTriangles.size() % sDetailTriangleSize == 0);
    assert(isSound(view));
    const Header header{ .mMinHeight = view.mMinHeight,
        .mMaxHeight = view.mMaxHeight,
        .mDetailOffset = view.mDetailOffset,
        .mVertices = static_cast<std::uint16_t>(view.mVertices.size()),
        .mPolygons = static_cast<std::uint16_t>(view.mAreas.size()),
        .mDetailVertices = static_cast<std::uint32_t>(view.mDetailVertices.size() / 3),
        .mDetailTriangles = static_cast<std::uint32_t>(view.mDetailTriangles.size() / sDetailTriangleSize) };

    const Layout layout = makeLayout(header);
    mBytes.resize(layout.mSize);
    std::memcpy(mBytes.data(), &header, sizeof(header));
    write(mBytes, layout.mDetailVertices, view.mDetailVertices);
    write(mBytes, layout.mVertices, view.mVertices);
    write(mBytes, layout.mPolygons, view.mPolygons);
    write(mBytes, layout.mDetailMeshes, view.mDetailMeshes);
    write(mBytes, layout.mAreas, view.mAreas);
    write(mBytes, layout.mDetailTriangles, view.mDetailTriangles);
}

TileMesh::TileMesh(Unchecked, ByteBuffer bytes)
    : mBytes(std::move(bytes)) {}

std::optional<TileMesh> TileMesh::parse(ByteBuffer bytes) {
    if (!TileBlock::parse(bytes)) {
        return std::nullopt;
    }
    return TileMesh(Unchecked{}, std::move(bytes));
}

ByteBuffer TileMesh::takeBytes() && {
    return std::move(mBytes);
}

TileBlock::TileBlock(const TileMesh& mesh)
    : mBytes(mesh.getBytes()) {}

TileBlock::TileBlock(const std::span<const std::byte> bytes)
    : mBytes(bytes) {}

std::optional<TileBlock> TileBlock::parse(const std::span<const std::byte> bytes) {
    // The block's typed arrays are read directly at their offsets.
    if (bytes.size() < sizeof(Header) || reinterpret_cast<std::uintptr_t>(bytes.data()) % sAlignment != 0
        || makeLayout(readHeader(bytes)).mSize != bytes.size()) {
        return std::nullopt;
    }
    const TileBlock mesh(bytes);
    if (!isSound(mesh.view())) {
        return std::nullopt;
    }
    return mesh;
}

bool TileBlock::operator==(const TileBlock& other) const {
    return std::ranges::equal(mBytes, other.mBytes);
}

TileMeshView TileBlock::view() const {
    const Header header = readHeader(mBytes);
    const Layout layout = makeLayout(header);
    return TileMeshView{ .mMinHeight = header.mMinHeight,
        .mMaxHeight = header.mMaxHeight,
        .mDetailOffset = header.mDetailOffset,
        .mDetailMeshes = spanAt<std::array<std::uint8_t, 2>>(mBytes, layout.mDetailMeshes, layout.mAreas),
        .mDetailVertices = spanAt<float>(mBytes, layout.mDetailVertices, layout.mVertices),
        .mVertices = spanAt<VoxelCorner>(mBytes, layout.mVertices, layout.mPolygons),
        .mPolygons = spanAt<std::uint16_t>(mBytes, layout.mPolygons, layout.mDetailMeshes),
        .mAreas = spanAt<std::uint8_t>(mBytes, layout.mAreas, layout.mDetailTriangles),
        .mDetailTriangles = spanAt<std::uint8_t>(mBytes, layout.mDetailTriangles, layout.mSize) };
}
} // namespace Nav
