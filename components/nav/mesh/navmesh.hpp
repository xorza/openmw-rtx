#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

#include <DetourNavMesh.h>

#include <components/misc/guarded.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/tilewindow.hpp>

#include "meshqueries.hpp"

namespace Nav {
struct BuildSettings;
struct DetourSettings;

/// A tile the mesh has, for who draws it.
struct TilePuts {
    TilePosition mTile;

    /// The mesh's revision as the tile was last put: one that differs is another tile.
    std::uint64_t mRevision = 0;

    /// How often the tile was put since it came into the area.
    std::uint32_t mPuts = 0;
};

/// What a mesh has of a tile: nothing yet, the answer that there is nothing to walk on, or ground.
enum class TileState : std::uint8_t { Unknown, Empty, Walkable };

/// The walkable ground round the player for walkers of one size: Detour's mesh under a lock of its own.
///
/// **It alone knows which tiles it has** (`docs/navigator.md`), those with nothing to walk on among them.
class NavMesh {
public:
    /// Empty, and of no area.
    NavMesh(const BuildSettings& settings, const DetourSettings& detour, std::int32_t tilesMost);
    ~NavMesh() = default;

    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;

    /// The tiles it may have from now on. It has none of those outside from this call, and Detour's mesh lets go of
    /// them in `removeLeft`.
    void setArea(const TileArea& area);

    /// Takes one tile that has left the area out of Detour's mesh, and answers whether there was one.
    bool removeLeft();

    TileState getState(const TilePosition& tile) const;

    /// Takes `bytes` as the tile there, in place of the one it has. Nothing for a tile outside the area, which was
    /// finished too late.
    void put(const TilePosition& tile, TileBytes&& bytes);

    /// There is nothing to walk on in `tile`.
    void putEmpty(const TilePosition& tile);

    /// What the mesh is asked with. It stands still for as long as this is held.
    Misc::Locked<MeshQueries> query() const { return { mMutex, mQueries }; }

    /// Goes up with each change to what is drawn of it.
    std::uint64_t getRevision() const;

    /// Fills `tiles` with those it has something to walk on in.
    void collectTiles(std::vector<TilePuts>& tiles) const;

private:
    struct Slot {
        TilePosition mTile;
        TileState mState = TileState::Unknown;
        std::uint32_t mPuts = 0;
        std::uint64_t mRevision = 0;
        dtTileRef mRef = 0;
        TileBytes mBytes;
    };

    struct Left {
        TilePosition mTile;
        dtTileRef mRef = 0;
        TileBytes mBytes;
    };

    const std::size_t mTilesMost;

    mutable std::mutex mMutex;
    TileArea mArea;
    TileWindow<Slot> mSlots;

    /// Out of the area and still in Detour's mesh.
    std::vector<Left> mLeft;
    std::size_t mWalkable = 0;
    std::uint64_t mRevision = 0;
    dtNavMesh mMesh;

    /// A search is kept in what makes it.
    mutable MeshQueries mQueries;

    /// The slot of `tile`, one of the area's, with nothing in it but the count of its puts.
    Slot& makeRoom(const TilePosition& tile);

    void removeTile(dtTileRef ref);

    /// The tile `ref` was put into Detour's mesh or taken out of it.
    void updateIslands(dtTileRef ref);

    void removeLastLeft();
};
} // namespace Nav
