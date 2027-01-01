#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/nav/types/voxelcorner.hpp>

namespace Nav {
class TileMesh;

/// Horizontal coordinates X and Z start at the tile's corner. Heights are in world space.
struct TileMeshView {
    float mMinHeight = 0.0f;
    float mMaxHeight = 0.0f;

    /// Cropping the square field's border can leave the same rounding offset on both horizontal axes.
    float mDetailOffset = 0.0f;

    /// Additional vertices and triangles per polygon. The first triangle indices name the polygon's own corners.
    std::span<const std::array<std::uint8_t, 2>> mDetailMeshes;
    std::span<const float> mDetailVertices;

    /// In voxels, from the tile's corner and `mMinHeight`.
    std::span<const VoxelCorner> mVertices;

    /// `2 * TileMesh::sPolygonVertices` a polygon: its vertices, then what lies past each edge.
    std::span<const std::uint16_t> mPolygons;
    std::span<const std::uint8_t> mAreas;
    std::span<const std::uint8_t> mDetailTriangles;
};

/// A validated mesh borrowed from a single tile or from a place's contiguous storage.
class TileBlock {
public:
    static constexpr std::size_t sAlignment = alignof(float);

    explicit TileBlock(const TileMesh& mesh);

    static std::optional<TileBlock> parse(std::span<const std::byte> bytes);

    bool isEmpty() const { return view().mAreas.empty(); }

    TileMeshView view() const;

    std::span<const std::byte> getBytes() const { return mBytes; }

    bool operator==(const TileBlock& other) const;

private:
    explicit TileBlock(std::span<const std::byte> bytes);

    std::span<const std::byte> mBytes;
};

/// An independently owned tile in its stored form.
class TileMesh {
public:
    /// How many corners a polygon has room for: the graph's own bound, so a tile is laid out alike whatever the
    /// settings.
    static constexpr std::size_t sPolygonVertices = 6;

    /// The place of a corner a polygon has not.
    static constexpr std::uint16_t sNoVertex = 0xffff;

    /// The most polygons a neighbour's index can name, its top bit being what marks a border.
    static constexpr std::size_t sPolygonsMost = 0x7fff;

    /// A tile with nothing to walk on.
    TileMesh();

    explicit TileMesh(const TileMeshView& view);

    /// The tile `bytes` hold, or nothing where a count or an index in them does not fit the rest.
    static std::optional<TileMesh> parse(ByteBuffer bytes);

    /// Whether there is nothing to walk on: an answer, which is kept as any other.
    bool isEmpty() const { return getPolygonCount() == 0; }

    std::size_t getPolygonCount() const { return view().mAreas.size(); }

    TileMeshView view() const { return TileBlock(*this).view(); }

    std::span<const std::byte> getBytes() const { return mBytes; }

    ByteBuffer takeBytes() &&;

    bool operator==(const TileMesh&) const = default;

private:
    struct Unchecked {};

    TileMesh(Unchecked, ByteBuffer bytes);

    ByteBuffer mBytes;
};
} // namespace Nav
