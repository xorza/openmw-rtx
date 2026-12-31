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
#include <vector>

#include <glm/vec3.hpp>
#include <osg/Vec2i>

#include "graphtile.hpp"
#include "polygonref.hpp"
#include "side.hpp"

namespace Nav {
/// What a graph has room for. The bits to tell its tiles and its polygons by are 22 at the most.
struct GraphShape {
    float mTileSide = 0;
    std::int32_t mTilesMost = 0;

    /// In one tile, its connections among them.
    std::int32_t mPolygonsMost = 0;
};

/// The places from the first to the last, both among them. None where the last is before the first.
struct GraphArea {
    osg::Vec2i mFirst{ 0, 0 };
    osg::Vec2i mLast{ -1, -1 };
};

/// Tiles joined where their borders meet, one a place.
///
/// Places are the mesh's own, its height second.
class TileGraph {
public:
    explicit TileGraph(const GraphShape& shape);

    /// Joins `tile` to those round it, and answers its index. Its place is free, and there is room.
    std::uint32_t add(GraphTile&& tile);

    /// Takes the tile at `place`, which has one, away from those round it, and answers the index it had.
    std::uint32_t remove(const osg::Vec2i& place);

    /// The index of the tile at `place`.
    std::optional<std::uint32_t> findAt(const osg::Vec2i& place) const;

    /// The tile at `index`, one of `getTilesMost`, or null.
    const GraphTile* getTile(const std::uint32_t index) const {
        const std::optional<GraphTile>& tile = mSlots[index].mTile;
        return tile.has_value() ? &*tile : nullptr;
    }

    std::size_t getTilesMost() const { return mSlots.size(); }

    float getTileSide() const { return mTileSide; }

    /// The least one that holds every tile's place.
    const GraphArea& getArea() const { return mArea; }

    PolygonRef getRef(std::uint32_t tile, std::uint32_t polygon) const;

    /// Of a polygon whose tile is still there.
    PolygonIndices getIndices(PolygonRef polygon) const;

private:
    /// Ends a list of slots.
    static constexpr std::uint32_t sNone = 0xffffffff;

    struct Slot {
        std::optional<GraphTile> mTile;

        /// Which tile of the slot's this is, or the next will be. Never nought, so that no polygon's ref is.
        std::uint32_t mGeneration = 1;

        /// The next free slot, or the next whose tile's place shares a bucket.
        std::uint32_t mNext = sNone;
    };

    const float mTileSide;
    const std::uint32_t mPolygonBits;
    const std::uint32_t mTileBits;
    std::vector<Slot> mSlots;

    /// The first slot of each, by the hash of its tile's place.
    std::vector<std::uint32_t> mBuckets;
    std::uint32_t mFree = 0;
    GraphArea mArea;

    void updateArea();

    std::size_t getBucket(const osg::Vec2i& place) const;

    void linkInside(std::uint32_t index);

    /// Links the connections of the tile at `index` to where they start.
    void linkStarts(std::uint32_t index);

    /// Links the edges of the tile at `from` on its border `side` to those of the tile at `to` past it.
    void linkBorder(std::uint32_t from, std::uint32_t to, std::uint8_t side);

    /// Links the connections of the tile at `from` that end past `side`, or inside for `sNoSide`, to where they end in
    /// the tile at `to`.
    void linkEnds(std::uint32_t from, std::uint32_t to, std::uint8_t side);
};
} // namespace Nav
