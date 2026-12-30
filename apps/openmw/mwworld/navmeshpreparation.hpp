#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/misc/jobprogress.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/resource/bulletshapemanager.hpp>

#include "navmeshplaces.hpp"

namespace ESM {
class ReadersCache;
}

namespace Nav {
struct BuildSettings;
}

namespace Resource {
class ResourceSystem;
}

namespace MWWorld {
class ESMStore;

/// **The navigation mesh of the whole world, built on the loading screen** so that play reads it (`docs/navigator.md`,
/// "The world's tiles are built on the first start's loading screen"): each place loaded as the game loads it, by
/// threads that each do one from end to end.
///
/// A place is stored as it is done, and one that is stored already is only keyed, so a start that was stopped is taken
/// up where it stood.
class NavMeshPreparation {
public:
    struct Setup {
        const ESMStore& mStore;

        /// The content files, which nothing else reads meanwhile.
        ESM::ReadersCache& mReaders;
        Resource::ResourceSystem& mResources;
        const Nav::BuildSettings& mSettings;
        Nav::TileStore& mTiles;

        /// How many threads build.
        std::size_t mHands = 1;
    };

    /// Starts the threads. All that `setup` names outlives this.
    explicit NavMeshPreparation(const Setup& setup);

    /// Stops each thread after the tile it is at.
    ~NavMeshPreparation();

    NavMeshPreparation(const NavMeshPreparation&) = delete;
    NavMeshPreparation& operator=(const NavMeshPreparation&) = delete;

    /// How many of the places are done, once all of them are and stand on the disk, or `patience` passed.
    Misc::JobProgress await(std::chrono::milliseconds patience);

    /// Once `await` says it is done: says in the store that `content` is prepared.
    void finish(const ContentStore::Key& content);

private:
    struct LoadedCell;

    const Setup mSetup;
    const std::chrono::steady_clock::time_point mStart = std::chrono::steady_clock::now();
    const std::uint64_t mWrittenBefore;
    const std::vector<NavMeshPlace> mPlaces;

    /// One a place, each written by the thread that does it.
    std::vector<Nav::StoredPlace> mBaked;

    /// Its own, which goes with it: the game's are the physics'.
    Resource::BulletShapeManager mShapes;

    /// The content files have no lock of their own.
    std::mutex mReading;

    std::mutex mMutex;
    std::condition_variable mHasDone;
    std::size_t mDone = 0;

    std::atomic<std::size_t> mNext = 0;

    /// Joined before what they work on goes.
    std::vector<std::jthread> mThreads;

    void serve(const std::stop_token& stop) noexcept;

    std::optional<Nav::StoredPlace> bake(const InteriorPlace& place, const std::stop_token& stop);
    std::optional<Nav::StoredPlace> bake(const ExteriorPlace& place, const std::stop_token& stop);

    /// Reads a cell of the content, and its land where it has any, to the end of `cells`.
    const LoadedCell& load(const ESM::Cell& record, std::list<LoadedCell>& cells);
};
} // namespace MWWorld
