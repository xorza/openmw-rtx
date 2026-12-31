#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/misc/jobprogress.hpp>
#include <components/nav/store/tilestore.hpp>

#include "navmeshplaceloader.hpp"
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
/// "The world's tiles are built on the first start's loading screen"), by threads that each do a place from end to
/// end.
///
/// A place is stored as it is done, and one that is stored already is only keyed, so a start that was stopped is taken
/// up where it stood.
class NavMeshPreparation {
public:
    struct Setup {
        const ESMStore& mStore;

        /// Nothing else reads them meanwhile.
        ESM::ReadersCache& mReaders;
        Resource::ResourceSystem& mResources;
        const Nav::BuildSettings& mSettings;
        Nav::TileStore& mTiles;

        /// What to build, `collectNavMeshPlaces` for the whole world.
        std::vector<NavMeshPlace> mPlaces;

        /// How many threads build.
        std::size_t mHands = 1;
    };

    /// Starts the threads. All that `setup` names outlives this.
    explicit NavMeshPreparation(Setup setup);

    /// Stops each thread after the tile it is at.
    ~NavMeshPreparation();

    NavMeshPreparation(const NavMeshPreparation&) = delete;
    NavMeshPreparation& operator=(const NavMeshPreparation&) = delete;

    /// How many of the places are done, once all of them are and stand on the disk, or `patience` passed.
    Misc::JobProgress await(std::chrono::milliseconds patience);

    /// Once `await` says it is done: says in the store that `content` is prepared.
    void finish(const ContentStore::Key& content);

private:
    const Setup mSetup;
    const std::chrono::steady_clock::time_point mStart = std::chrono::steady_clock::now();
    const std::uint64_t mWrittenBefore;

    /// One a place, each written by the thread that does it.
    std::vector<Nav::StoredPlace> mBaked;

    NavMeshPlaceLoader mLoader;

    std::mutex mMutex;
    std::condition_variable mHasDone;
    std::size_t mDone = 0;

    std::atomic<std::size_t> mNext = 0;

    /// Joined before what they work on goes.
    std::vector<std::jthread> mThreads;

    void serve(const std::stop_token& stop) noexcept;

    std::optional<Nav::StoredPlace> bake(const NavMeshPlace& place, const std::stop_token& stop);
};
} // namespace MWWorld
