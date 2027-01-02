#include "navmeshpreparation.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <memory>
#include <utility>

#include <components/debug/debuglog.hpp>
#include <components/nav/navigator/bakeplace.hpp>
#include <components/threads/threadsystem.hpp>

namespace MWWorld {
namespace {
constexpr Threads::Hands sHands = Threads::Hands::AllButOne;
} // namespace

NavMeshPreparation::NavMeshPreparation(Setup setup)
    : mSetup(std::move(setup))
    , mWrittenBefore(mSetup.mTiles.getStats().mWritten)
    , mBaked(mSetup.mPlaces.size())
    , mTimes(mSetup.mPlaces.size())
    , mLoader(mSetup.mStore, mSetup.mLands, mSetup.mResources, mSetup.mSettings) {
    if (mBaked.empty()) {
        return;
    }
    const auto count = static_cast<std::uint32_t>(mBaked.size());
    mJob.start(mSetup.mThreads, "navmesh", count, [this](const std::stop_token& stop, Threads::Job& job) {
        mSetup.mThreads.runInParallel(
            "navmesh", mBaked.size(), sHands, Threads::Priority::Normal, stop, [] { return 0; },
            [&](const std::size_t at) {
                const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
                bakeOrWarn(at, stop);
                mTimes[at] = std::chrono::steady_clock::now() - begun;
                job.advance();
            }
        );
    });
}

Threads::JobProgress NavMeshPreparation::await(const std::chrono::milliseconds patience) {
    const std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + patience;
    const Threads::JobProgress built = mBaked.empty() ? Threads::JobProgress{} : mJob.waitFor(patience);

    // The first rooms are asked of the disk, which has not what is still on its way there.
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
    const bool isStored
        = built.isDone() && mSetup.mTiles.flushFor(std::max(left, std::chrono::milliseconds::zero())) == 0;
    return Threads::JobProgress::of(built.mMade, built.mCount, isStored);
}

Nav::PlaceIndex NavMeshPreparation::finish(const ContentStore::Key& content) {
    const std::uint64_t written = mSetup.mTiles.getStats().mWritten - mWrittenBefore;
    Nav::PlaceIndex places(mBaked);
    mSetup.mTiles.writeIndex(content, places);
    Log(Debug::Info) << std::format(
        "Prepared the navigation mesh of {} places in {:.2f} s on {} threads: {} were built, and the rest stood",
        mBaked.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - mStart).count(), countThreads(),
        written
    );
    return places;
}

std::size_t NavMeshPreparation::countThreads() const {
    return mSetup.mThreads.countHands(sHands, mBaked.size());
}

void NavMeshPreparation::bakeOrWarn(const std::size_t at, const std::stop_token& stop) {
    try {
        if (std::optional<Nav::StoredPlace> baked = bake(mSetup.mPlaces[at], stop)) {
            mBaked[at] = std::move(*baked);
        }
    } catch (const std::exception& e) {
        Log(Debug::Warning) << "The navigation mesh of a place is left to play: " << e.what();
    }
}

std::optional<Nav::StoredPlace> NavMeshPreparation::bake(const NavMeshPlace& place, const std::stop_token& stop) {
    const std::unique_ptr<const LoadedPlace> loaded = mLoader.load(place, stop);
    if (loaded == nullptr) {
        return std::nullopt;
    }
    const std::optional<std::vector<Nav::Ground>> grounds
        = Nav::gatherPlace(loaded->mScene, loaded->mTiles, mSetup.mSettings, stop);
    if (!grounds.has_value()) {
        return std::nullopt;
    }
    return Nav::bakePlace(*grounds, loaded->mSizes, mSetup.mSettings, mSetup.mTiles, stop);
}
} // namespace MWWorld
