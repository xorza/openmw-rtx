#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/threads/job.hpp>
#include <components/threads/jobprogress.hpp>

#include "navmeshplaceloader.hpp"
#include "navmeshplaces.hpp"

namespace Threads {
class ThreadSystem;
}

namespace Nav {
struct BuildSettings;
}

namespace Resource {
class ResourceSystem;
}

namespace MWWorld {
class ESMStore;
class LandManager;

/// **The navigation mesh of the whole world, built on the loading screen** so that play reads it (`docs/navigator.md`,
/// "The world's tiles are built on the first start's loading screen"), by threads that each do a place from end to
/// end: every CPU but the main thread's, which draws the screen and sleeps.
///
/// A place is stored as it is done, and one that is stored already is only keyed, so a start that was stopped is taken
/// up where it stood.
class NavMeshPreparation {
public:
    struct Setup {
        Threads::ThreadSystem& mThreads;
        const ESMStore& mStore;
        LandManager& mLands;
        Resource::ResourceSystem& mResources;
        const Nav::BuildSettings& mSettings;
        Nav::TileStore& mTiles;

        /// What to build, `collectNavMeshPlaces` for the whole world.
        std::vector<NavMeshPlace> mPlaces;
    };

    /// Starts the threads. All that `setup` names outlives this.
    explicit NavMeshPreparation(Setup setup);

    /// Stops each thread after the tile it is at.
    ~NavMeshPreparation() = default;

    NavMeshPreparation(const NavMeshPreparation&) = delete;
    NavMeshPreparation& operator=(const NavMeshPreparation&) = delete;

    /// How many of the places are done, once all of them are and stand on the disk, or `patience` passed.
    Threads::JobProgress await(std::chrono::milliseconds patience);

    /// Once `await` says it is done: says in the store that `content` is prepared, and answers where its tiles are. **A
    /// place that could not be built is named with none**: play builds its tiles as it comes there, and keeps them.
    Nav::PlaceIndex finish(const ContentStore::Key& content);

    /// What was built of each of `Setup::mPlaces`, and how long a thread was at it. Once `await` says it is done.
    std::span<const Nav::StoredPlace> getBaked() const { return mBaked; }

    std::span<const std::chrono::nanoseconds> getTimes() const { return mTimes; }

    std::size_t countThreads() const;

private:
    const Setup mSetup;
    const std::chrono::steady_clock::time_point mStart = std::chrono::steady_clock::now();
    const std::uint64_t mWrittenBefore;

    /// One a place, each written by the thread that does it.
    std::vector<Nav::StoredPlace> mBaked;
    std::vector<std::chrono::nanoseconds> mTimes;

    NavMeshPlaceLoader mLoader;

    /// Not started where there is no place. Joined before what it works on goes.
    Threads::Job mJob;

    std::optional<Nav::StoredPlace> bake(const NavMeshPlace& place, const std::stop_token& stop);

    /// Bakes the place numbered `at`, or tells what it threw and leaves it to play.
    void bakeOrWarn(std::size_t at, const std::stop_token& stop);
};
} // namespace MWWorld
