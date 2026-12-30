#include "navmeshpreparation.hpp"

#include <algorithm>
#include <cassert>
#include <exception>
#include <format>
#include <memory>
#include <span>
#include <utility>
#include <variant>

#include <components/debug/debuglog.hpp>
#include <components/esm/esmterrain.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/nav/navigator/bakeplace.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/resource/resourcesystem.hpp>

#include "cell.hpp"
#include "cellstore.hpp"
#include "esmstore.hpp"
#include "navigatorcontent.hpp"
#include "store.hpp"

namespace MWWorld {
/// A cell as the content has it, which the game's own cells know nothing of.
struct NavMeshPreparation::LoadedCell {
    LoadedCell(const ESM::Cell& record, const ESMStore& store, ESM::ReadersCache& readers)
        : mCell(Cell(record), store, readers) {}

    CellStore mCell;

    /// Null where the cell has no heights.
    std::unique_ptr<const ESM::LandData> mLand;
};

NavMeshPreparation::NavMeshPreparation(const Setup& setup)
    : mSetup(setup)
    , mWrittenBefore(setup.mTiles.getStats().mWritten)
    , mPlaces(collectNavMeshPlaces(setup.mStore))
    , mBaked(mPlaces.size())
    , mShapes(
          setup.mResources.getVFS(),
          setup.mResources.getSceneManager(),
          setup.mResources.getNifFileManager(),
          setup.mResources.getCacheBudget()
      ) {
    mThreads.reserve(setup.mHands);
    for (std::size_t i = 0; i < setup.mHands; ++i) {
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
    const bool isBuilt = mHasDone.wait_until(lock, until, [&] { return mDone == mPlaces.size(); });
    const auto done = static_cast<std::uint32_t>(mDone);
    lock.unlock();

    // The first rooms are asked of the disk, which has not what is still on its way there.
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
    const bool isStored = isBuilt && mSetup.mTiles.flushFor(std::max(left, std::chrono::milliseconds::zero())) == 0;
    return Misc::JobProgress::of(done, static_cast<std::uint32_t>(mPlaces.size()), isStored);
}

void NavMeshPreparation::finish(const ContentStore::Key& content) {
    mThreads.clear();
    assert(mDone == mPlaces.size());
    const std::uint64_t written = mSetup.mTiles.getStats().mWritten - mWrittenBefore;
    mSetup.mTiles.writeIndex(content, mBaked);
    Log(Debug::Info) << std::format(
        "Prepared the navigation mesh of {} places in {:.2f} s on {} threads: {} were built, and the rest stood",
        mPlaces.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - mStart).count(), mSetup.mHands,
        written
    );
}

// What a place throws is told and the place left to play. An exception from telling ends the process.
// NOLINTNEXTLINE(bugprone-exception-escape)
void NavMeshPreparation::serve(const std::stop_token& stop) noexcept {
    for (std::size_t at = mNext.fetch_add(1); at < mPlaces.size(); at = mNext.fetch_add(1)) {
        try {
            std::optional<Nav::StoredPlace> baked
                = std::visit([&](const auto& place) { return bake(place, stop); }, mPlaces[at]);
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

std::optional<Nav::StoredPlace> NavMeshPreparation::bake(const InteriorPlace& place, const std::stop_token& stop) {
    std::list<LoadedCell> cells;
    const CellStore& cell = load(*place.mCell, cells).mCell;
    const VFS::Manager& vfs = *mSetup.mResources.getVFS();

    Nav::Scene scene(mSetup.mSettings, std::chrono::nanoseconds::zero());
    {
        Nav::SceneEdit edit = scene.edit();
        addNavigatorCell(edit, cell, nullptr, mShapes, vfs);
    }
    const std::vector<Nav::AgentVoxels> sizes = collectAgentSizes(cell, mSetup.mStore, mSetup.mSettings, mShapes, vfs);
    return Nav::bakePlace(scene, scene.getRange(), sizes, mSetup.mSettings, mSetup.mTiles, stop);
}

std::optional<Nav::StoredPlace> NavMeshPreparation::bake(const ExteriorPlace& place, const std::stop_token& stop) {
    const std::optional<Nav::AgentVoxels> size = Nav::toVoxels(getDefaultAgentBounds(), mSetup.mSettings);
    if (!size.has_value()) {
        return Nav::StoredPlace{};
    }

    // The heights are views of the lands, which outlive the scene.
    std::list<ESM::Cell> unrecorded;
    std::list<LoadedCell> cells;
    Nav::Scene scene(mSetup.mSettings, std::chrono::nanoseconds::zero());
    for (std::int32_t x = place.mCell.x() - 1; x <= place.mCell.x() + 1; ++x) {
        for (std::int32_t y = place.mCell.y() - 1; y <= place.mCell.y() + 1; ++y) {
            if (stop.stop_requested()) {
                return std::nullopt;
            }
            const ESM::Cell* record = mSetup.mStore.get<ESM::Cell>().search(x, y);
            if (record == nullptr) {
                // The game makes up a cell where the content has none, with nothing in it.
                ESM::Cell& made = unrecorded.emplace_back();
                made.blank();
                made.mData.mX = x;
                made.mData.mY = y;
                record = &made;
            }
            const LoadedCell& loaded = load(*record, cells);
            Nav::SceneEdit edit = scene.edit();
            addNavigatorCell(edit, loaded.mCell, loaded.mLand.get(), mShapes, *mSetup.mResources.getVFS());
        }
    }
    return Nav::bakePlace(
        scene, getTilesCentredIn(place.mCell, mSetup.mSettings), std::span(&*size, 1), mSetup.mSettings, mSetup.mTiles,
        stop
    );
}

const NavMeshPreparation::LoadedCell& NavMeshPreparation::load(const ESM::Cell& record, std::list<LoadedCell>& cells) {
    LoadedCell& loaded = cells.emplace_back(record, mSetup.mStore, mSetup.mReaders);
    {
        const std::scoped_lock lock(mReading);
        loaded.mCell.load();
    }
    if (loaded.mCell.isExterior()) {
        const ESM::Land* const land = mSetup.mStore.get<ESM::Land>().search(record.getGridX(), record.getGridY());
        if (land != nullptr) {
            auto data = std::make_unique<const ESM::LandData>(*land, ESM::Land::DATA_VHGT);
            if ((data->getLoadFlags() & ESM::Land::DATA_VHGT) != 0) {
                loaded.mLand = std::move(data);
            }
        }
    }
    return loaded;
}
} // namespace MWWorld
