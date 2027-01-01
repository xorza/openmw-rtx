#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <components/nav/graph/polygonref.hpp>
#include <components/nav/types/flags.hpp>

namespace Nav {
class GraphTile;
class TileGraph;

/// Which polygons of a graph a walker can get between, so a goal out of reach is known without a search
/// (`docs/navigator.md`).
///
/// **It may join too much and never too little**: a link one way counts as both.
class Islands {
public:
    /// Of a graph with room for `tilesMost` tiles.
    explicit Islands(std::size_t tilesMost);

    /// The tile at `index` of `graph` was put or taken away, the last change to it.
    void update(const TileGraph& graph, std::uint32_t index);

    /// Whether one that may use `include` gets from polygon `from` to polygon `to`, which are both open to it.
    bool areJoined(const TileGraph& graph, PolygonRef from, PolygonRef to, Flags include);

private:
    /// Two groups with a link between them: one of the tile that holds this, and one of the tile at `mTile`.
    struct Joint {
        std::uint32_t mTile;
        std::uint16_t mOwn;
        std::uint16_t mOther;

        auto operator<=>(const Joint&) const = default;
    };

    /// A tile's polygons in groups, each of one set of flags and joined inside the tile. A connection is one alone.
    struct Tile {
        /// A polygon's group.
        std::vector<std::uint16_t> mGroups;

        /// A group's flags.
        std::vector<Flags> mFlags;

        /// Each once, in order.
        std::vector<Joint> mJoints;
    };

    /// The groups of the whole mesh by the island each is of, for one set of flags.
    struct Numbering {
        std::uint64_t mRevision = 0;
        std::vector<std::uint32_t> mIslands;
    };

    /// One for each set of the four flags there are.
    static constexpr std::size_t sFlagSets = 16;

    std::vector<Tile> mTiles;

    /// Goes up with each change. A numbering of another is out of date.
    std::uint64_t mRevision = 1;

    /// The first group of each tile, counted over the whole mesh, and past the last tile how many there are.
    std::vector<std::uint32_t> mStarts;
    std::uint64_t mStartsRevision = 0;
    std::array<Numbering, sFlagSets> mNumberings;
    std::vector<std::uint32_t> mScratch;

    void group(const GraphTile& from, std::uint32_t index, const TileGraph& graph);

    void join(const GraphTile& from, std::uint32_t index, const TileGraph& graph);

    void number(Numbering& numbering, Flags include);

    std::uint32_t getGroup(const TileGraph& graph, PolygonRef polygon) const;
};
} // namespace Nav
