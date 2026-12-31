#include "navmeshpreparation.hpp"

#include <algorithm>
#include <cassert>
#include <exception>
#include <format>
#include <memory>
#include <utility>

#include <components/debug/debuglog.hpp>
#include <components/nav/navigator/bakeplace.hpp>

namespace MWWorld {
NavMeshPreparation::NavMeshPreparation(Setup setup)
    : mSetup(std::move(setup))
    , mWrittenBefore(mSetup.mTiles.getStats().mWritten)
    , mBaked(mSetup.mPlaces.size())
    , mLoader(mSetup.mStore, mSetup.mReaders, mSetup.mResources, mSetup.mSettings) {
    mThreads.reserve(mSetup.mHands);
    for (std::size_t i = 0; i < mSetup.mHands; ++i) {
        mThreads.emplace_back([this](const std::stop_token& stop) { serve(stop); });
    }
}

NavMeshPreparation::~NavMeshPreparation() {
    // All of them told before the first is waited for.
    for (std::jthread& thread : mThreads) {
        thread.request_stop();
    }
}

Misc::JobProgress NavMeshPreparation::await(const std::chrono::milliseconds patience) {
    const std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + patience;
    std::unique_lock lock(mMutex);
    const bool isBuilt = mHasDone.wait_until(lock, until, [&] { return mDone == mSetup.mPlaces.size(); });
    const auto done = static_cast<std::uint32_t>(mDone);
    lock.unlock();

    // The first rooms are asked of the disk, which has not what is still on its way there.
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
    const bool isStored = isBuilt && mSetup.mTiles.flushFor(std::max(left, std::chrono::milliseconds::zero())) == 0;
    return Misc::JobProgress::of(done, static_cast<std::uint32_t>(mSetup.mPlaces.size()), isStored);
}

void NavMeshPreparation::finish(const ContentStore::Key& content) {
    mThreads.clear();
    assert(mDone == mSetup.mPlaces.size());
    const std::uint64_t written = mSetup.mTiles.getStats().mWritten - mWrittenBefore;
    mSetup.mTiles.writeIndex(content, mBaked);
    Log(Debug::Info) << std::format(
        "Prepared the navigation mesh of {} places in {:.2f} s on {} threads: {} were built, and the rest stood",
        mSetup.mPlaces.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - mStart).count(), mSetup.mHands,
        written
    );
}

// What a place throws is told and the place left to play. An exception from telling ends the process.
// NOLINTNEXTLINE(bugprone-exception-escape)
void NavMeshPreparation::serve(const std::stop_token& stop) noexcept {
    for (std::size_t at = mNext.fetch_add(1); at < mSetup.mPlaces.size(); at = mNext.fetch_add(1)) {
        try {
            std::optional<Nav::StoredPlace> baked = bake(mSetup.mPlaces[at], stop);
            if (!baked.has_value()) {
                return;
            }
            mBaked[at] = std::move(*baked);
        } catch (const std::exception& e) {
            Log(Debug::Warning) << "The navigation mesh of a place is left to play: " << e.what();
        }
        {
            const std::scoped_lock lock(mMutex);
            ++mDone;
        }
        mHasDone.notify_all();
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
