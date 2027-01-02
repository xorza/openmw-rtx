#include "navmeshplaceloader.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <variant>

#include <components/esm/esmterrain.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esmterrain/storage.hpp>
#include <components/resource/resourcesystem.hpp>

#include "cell.hpp"
#include "esmstore.hpp"
#include "landmanager.hpp"
#include "navigatorcontent.hpp"
#include "store.hpp"

namespace MWWorld {
LoadedPlace::Cell::Cell(const ESM::Cell& record, const ESMStore& store)
    : mCell(MWWorld::Cell(record), store) {}

LoadedPlace::Cell::~Cell() = default;

LoadedPlace::LoadedPlace(const Nav::BuildSettings& settings)
    : mScene(settings, std::chrono::nanoseconds::zero()) {}

NavMeshPlaceLoader::NavMeshPlaceLoader(
    const ESMStore& store,
    LandManager& lands,
    Resource::ResourceSystem& resources,
    const Nav::BuildSettings& settings
)
    : mStore(store)
    , mLands(lands)
    , mResources(resources)
    , mSettings(settings)
    , mShapes(
          resources.getVFS(),
          resources.getSceneManager(),
          resources.getNifFileManager(),
          resources.getCacheBudget()
      ) {}

std::unique_ptr<const LoadedPlace> NavMeshPlaceLoader::load(const NavMeshPlace& place, const std::stop_token& stop) {
    return std::visit([&](const auto& one) { return load(one, stop); }, place);
}

std::unique_ptr<const LoadedPlace> NavMeshPlaceLoader::load(
    const InteriorPlace& place,
    const std::stop_token& /*stop*/
) {
    auto loaded = std::make_unique<LoadedPlace>(mSettings);
    const CellStore& cell = load(*place.mCell, loaded->mCells).mCell;
    const VFS::Manager& vfs = *mResources.getVFS();
    {
        Nav::SceneEdit edit = loaded->mScene.edit();
        addNavigatorCell(edit, cell, nullptr, mShapes, vfs);
    }
    loaded->mTiles = loaded->mScene.getRange();
    loaded->mSizes = collectAgentSizes(cell, mStore, mSettings, mShapes, vfs);
    return loaded;
}

std::unique_ptr<const LoadedPlace> NavMeshPlaceLoader::load(const ExteriorPlace& place, const std::stop_token& stop) {
    auto loaded = std::make_unique<LoadedPlace>(mSettings);
    for (std::int32_t x = place.mCell.x() - 1; x <= place.mCell.x() + 1; ++x) {
        for (std::int32_t y = place.mCell.y() - 1; y <= place.mCell.y() + 1; ++y) {
            if (stop.stop_requested()) {
                return nullptr;
            }
            const ESM::Cell* record = mStore.get<ESM::Cell>().search(x, y);
            if (record == nullptr) {
                // The game makes up a cell where the content has none, with nothing in it.
                ESM::Cell& made = loaded->mUnrecorded.emplace_back();
                made.blank();
                made.mData.mX = x;
                made.mData.mY = y;
                record = &made;
            }
            const LoadedPlace::Cell& cell = load(*record, loaded->mCells);
            Nav::SceneEdit edit = loaded->mScene.edit();
            const ESM::LandData* const heights
                = cell.mLand == nullptr ? nullptr : cell.mLand->getData(ESM::Land::DATA_VHGT);
            addNavigatorCell(edit, cell.mCell, heights, mShapes, *mResources.getVFS());
        }
    }
    loaded->mTiles = getTilesCentredIn(place.mCell, mSettings);
    if (const std::optional<Nav::AgentVoxels> size = Nav::toVoxels(getDefaultAgentBounds(), mSettings)) {
        loaded->mSizes.push_back(*size);
    }
    return loaded;
}

const LoadedPlace::Cell& NavMeshPlaceLoader::load(const ESM::Cell& record, std::list<LoadedPlace::Cell>& cells) {
    LoadedPlace::Cell& loaded = cells.emplace_back(record, mStore);
    loaded.mCell.load();
    if (loaded.mCell.isExterior()) {
        loaded.mLand = mLands.getLand(loaded.mCell.getCell()->getExteriorCellLocation());
    }
    return loaded;
}
} // namespace MWWorld
