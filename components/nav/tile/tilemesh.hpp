#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <components/misc/bytebuffer.hpp>

namespace Nav {
/// The polygons of one tile, as Recast makes them and Detour's tile builder takes them: `x` and `y` from the tile's
/// own corner, heights the world's.
struct TileMeshView {
    float mMinHeight = 0.0f;
    float mMaxHeight = 0.0f;

    /// Four a polygon: the first detail vertex, how many, the first detail triangle, how many.
    std::span<const std::uint32_t> mDetailMeshes;
    std::span<const float> mDetailVertices;

    /// In voxels, from the tile's corner and `mMinHeight`.
    std::span<const std::uint16_t> mVertices;

    /// `2 * TileMesh::sPolygonVertices` a polygon: its vertices, then what lies past each edge.
    std::span<const std::uint16_t> mPolygons;
    std::span<const std::uint8_t> mAreas;
    std::span<const std::uint8_t> mDetailTriangles;
};

/// A tile's polygons in one block of memory, which is also the form they are stored in.
class TileMesh {
public:
    /// How many corners a polygon has room for: Detour's own bound, so a tile is laid out alike whatever the settings.
    static constexpr std::size_t sPolygonVertices = 6;

    /// The place of a corner a polygon has not.
    static constexpr std::uint16_t sNoVertex = 0xffff;

    /// The most polygons a neighbour's index can name, its top bit being what marks a border.
    static constexpr std::size_t sPolygonsMost = 0x7fff;

    /// A tile with nothing to walk on.
    TileMesh();

    explicit TileMesh(const TileMeshView& view);

    /// The tile `bytes` hold, or nothing where a count or an index in them does not fit the rest.
    static std::optional<TileMesh> parse(Misc::ByteBuffer bytes);

    /// Whether there is nothing to walk on: an answer, which is kept as any other.
    bool isEmpty() const { return getPolygonCount() == 0; }

    std::size_t getPolygonCount() const { return view().mAreas.size(); }

    TileMeshView view() const;

    std::span<const std::byte> getBytes() const { return mBytes; }

    bool operator==(const TileMesh&) const = default;

private:
    struct Unchecked {};

    TileMesh(Unchecked, Misc::ByteBuffer bytes);

    Misc::ByteBuffer mBytes;
};
} // namespace Nav
