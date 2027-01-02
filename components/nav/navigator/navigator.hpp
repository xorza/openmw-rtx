#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <osg/Vec3f>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/esm/refid.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilecache.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/cellgridbounds.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/threads/jobprogress.hpp>
#include <components/threads/thread.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

#include "settings.hpp"
#include "stats.hpp"
#include "tileschedule.hpp"

namespace Threads {
class ThreadSystem;
}

namespace Vitals {
class Board;
}

namespace Resource {
class CacheBudget;
}

namespace Nav {
class NavMesh;
enum class TileState : std::uint8_t;

/// A walker near the player has no ground to walk on yet.
inline constexpr Vitals::Flag sPathsLate{ .mName = "paths-late", .mWeight = Vitals::Weight::Cost };

/// The ground each size of walker can walk on round the player, kept in step with the scene by threads of its own.
///
/// All but `getNavMesh` and the figures is the main thread's. **An edit is ended before a wait**, as the threads read
/// the scene under the lock it holds. Locks nest one way: an edit's, this one's, a mesh's.
class Navigator {
public:
    /// @param store where tiles are kept across sessions, or null for nowhere. Outlives this.
    /// @param budget what the caches of the process may hold. Outlives this.
    /// @param places where the tiles built ahead of play are in `store`.
    Navigator(
        Threads::ThreadSystem& threads,
        Vitals::Board& board,
        const Settings& settings,
        TileStore* store,
        Resource::CacheBudget& budget,
        PlaceIndex places = {}
    );
    ~Navigator();

    Navigator(const Navigator&) = delete;
    Navigator& operator=(const Navigator&) = delete;

    SceneEdit edit() { return mScene.edit(); }

    /// The player is in `worldspace` now, with no cells but those of `bounds` loaded where it has a grid. Another
    /// worldspace empties the scene.
    void enter(SceneEdit& edit, ESM::RefId worldspace, const std::optional<CellGridBounds>& bounds);

    /// Asks for the tiles that changed in the scene and those that came near `player`.
    void update(SceneEdit& edit, const osg::Vec3f& player);

    /// `actor` walks at this size from now on, in place of the one it had. False for a size no mesh can be built for,
    /// at which it walks nowhere. A navigator that is off takes any and has a mesh for none.
    bool setWalker(ObjectId actor, const AgentBounds& bounds);

    /// `actor` walks no more, if it did.
    void removeWalker(ObjectId actor);

    /// Waits up to `patience` for the tiles near the player that are to be built where a mesh has no ground (`wait
    /// until min distance to player`), and tells how many are there of those lacking since the last `update`.
    Threads::JobProgress awaitRequired(std::chrono::milliseconds patience);

    /// Waits until every tile is as the scene is.
    void awaitAll();

    /// The mesh for walkers of this size, or null where there is none. Any thread's.
    std::shared_ptr<const NavMesh> getNavMesh(const AgentBounds& bounds) const;

    /// Fills `sizes` with those in use, in order.
    void collectSizes(std::vector<AgentBounds>& sizes) const;

    /// How far from the player, in the game's units, the mesh is sure to reach.
    float getReach() const;

    /// The box of tiles kept round the player.
    TileRange getRange() const;

    const Scene& getScene() const { return mScene; }

    const Settings& getSettings() const { return mSettings; }

    Stats getStats() const;

private:
    struct Walker {
        /// As the first of this size came.
        AgentBounds mBounds{};
        AgentVoxels mSize;

        /// How many actors. The mesh goes with the next `update` after the last.
        std::uint32_t mUsers = 0;

        /// Null where no size stands. Shared with the jobs at work, which may outlive the size.
        std::shared_ptr<NavMesh> mMesh;
    };

    struct Target {
        AgentVoxels mSize;
        std::shared_ptr<NavMesh> mMesh;
    };

    /// A thread's own, kept from one job to the next.
    struct Work {
        TileJob mJob;
        std::vector<Target> mTargets;
        Scene::GatherBuffers mGathering;
        TileGeometry mGeometry;
    };

    const Settings mSettings;
    const TileReach mReach;
    Scene mScene;
    TileCache mTiles;

    ESM::RefId mWorldspace;
    std::optional<CellGridBounds> mBounds;
    std::vector<TileRange> mChanged;

    mutable Mutex mMutex{ "navigator" };
    Condition mHasWork;
    Condition mHasEnded;

    TileSchedule mSchedule;

    /// What a wait would stand on (`TileSchedule::countRequired`), which play goes on without.
    Vitals::Figure mLateFigure;

    /// Each at the place of its bit in a `SizeMask`.
    std::array<Walker, 32> mWalkers;

    /// The place in `mWalkers` of each actor's size.
    std::unordered_map<ObjectId, std::size_t> mActors;
    TileArea mArea;
    bool mLacksTiles = false;
    std::size_t mRequiredMost = 0;

    /// Those with tiles that left the area to let go of, and those that are gone, which a thread destroys.
    std::vector<std::shared_ptr<NavMesh>> mLeavings;
    std::size_t mClearing = 0;
    bool mStops = false;

    /// None where the navigator is off.
    std::vector<Threads::Thread> mThreads;

    TileArea makeArea(const osg::Vec3f& player, const TileRange& stands) const;

    /// The place of the walker of `size`, or the count of places where there is none.
    std::size_t findWalker(const AgentVoxels& size) const;

    std::shared_ptr<NavMesh> makeMesh() const;

    /// Those of the walkers whose mesh has no more of `tile` than `most`.
    SizeMask findLacking(const TilePosition& tile, TileState most) const;

    SizeMask getSizes() const;

    void postTiles(const TileRange& tiles, bool unknownAlone);

    /// Hands `mesh` to a thread, which takes out of it what left the area.
    void clearLater(const std::shared_ptr<NavMesh>& mesh);

    void dropWalker(std::size_t index);

    void run() noexcept;

    void makeTile(Work& work);

    /// The tile of `target` on the ground gathered, or an empty one where it cannot be built.
    void makeTile(const Target& target, TileBlock mesh, const Work& work) const;

    void warn(const TilePosition& tile, const AgentVoxels& size, std::string_view reason) const;
};
} // namespace Nav
