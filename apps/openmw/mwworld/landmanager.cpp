#include "landmanager.hpp"

#include <cstdint>
#include <memory>
#include <utility>

#include <components/esm3/loadland.hpp>
#include <components/esm4/loadland.hpp>
#include <components/esm4/loadwrld.hpp>
#include <components/resource/cachestats.hpp>
#include <components/resource/resourcesystem.hpp>

#include "esmstore.hpp"

namespace MWWorld {
namespace {
constexpr std::int32_t sLoadFlags
    = ESM::Land::DATA_VCLR | ESM::Land::DATA_VHGT | ESM::Land::DATA_VNML | ESM::Land::DATA_VTEX;
}

LandManager::LandManager(const ESMStore& store, Resource::ResourceSystem& resources)
    : GenericResourceManager(resources.getCacheBudget())
    , mStore(store)
    , mResources(resources) {
    mResources.addResourceManager(this);
}

LandManager::~LandManager() {
    mResources.removeResourceManager(this);
}

std::shared_ptr<const ESMTerrain::LandObject> LandManager::getLand(ESM::ExteriorCellLocation cellIndex) {
    if (ESM::isEsm4Ext(cellIndex.mWorldspace)) {
        const ESM4::World* worldspace = mStore.get<ESM4::World>().find(cellIndex.mWorldspace);
        if (!worldspace->mParent.isZeroOrUnset() && worldspace->mParentUseFlags & ESM4::World::UseFlag_Land) {
            cellIndex.mWorldspace = worldspace->mParent;
        }
    }
    return mCache->getOrLoad(cellIndex, [&] { return load(cellIndex); });
}

Resource::Loaded<std::shared_ptr<const ESMTerrain::LandObject>> LandManager::load(
    const ESM::ExteriorCellLocation& cellIndex
) const {
    std::shared_ptr<const ESMTerrain::LandObject> landObj;
    if (ESM::isEsm4Ext(cellIndex.mWorldspace)) {
        if (const ESM4::Land* const land = mStore.get<ESM4::Land>().search(cellIndex)) {
            landObj = std::make_shared<const ESMTerrain::LandObject>(*land, sLoadFlags);
        }
    } else {
        const Store<ESM::Land>& lands = mStore.get<ESM::Land>();
        if (const ESM::Land* const land = lands.search(cellIndex.mX, cellIndex.mY)) {
            landObj = std::make_shared<const ESMTerrain::LandObject>(*land, sLoadFlags, lands.fileOf(*land));
        }
    }
    const std::uint64_t bytes = landObj == nullptr ? 0 : landObj->getBytes();
    return { .mValue = std::move(landObj), .mBytes = bytes };
}

void LandManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const {
    Resource::reportStats("Land", frameNumber, mCache->getStats(), *stats);
}
} // namespace MWWorld
