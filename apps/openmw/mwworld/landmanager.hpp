#pragma once

#include <cstdint>
#include <memory>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/esmterrain/storage.hpp>
#include <components/resource/budgetedobjectcache.hpp>
#include <components/resource/resourcemanager.hpp>

namespace osg {
class Stats;
}

namespace Resource {
class ResourceSystem;
}

namespace MWWorld {
class ESMStore;

/// **The one way the game reads the land**: each is read once from its content file while the caches' budget has room,
/// whoever asks (`docs/memory.md`).
/// @note May be used from any thread.
class LandManager
    : public Resource::GenericResourceManager<
          ESM::ExteriorCellLocation,
          std::shared_ptr<const ESMTerrain::LandObject>,
          Resource::BudgetedObjectCache<ESM::ExteriorCellLocation, std::shared_ptr<const ESMTerrain::LandObject>>> {
public:
    /// Both outlive this, which `resources` counts among its managers meanwhile.
    LandManager(const ESMStore& store, Resource::ResourceSystem& resources);
    ~LandManager() override;

    LandManager(const LandManager&) = delete;
    LandManager& operator=(const LandManager&) = delete;

    /// @note Will return nullptr if not found.
    std::shared_ptr<const ESMTerrain::LandObject> getLand(ESM::ExteriorCellLocation cellIndex);

    void reportStats(std::uint32_t frameNumber, osg::Stats* stats) const override;

private:
    const ESMStore& mStore;
    Resource::ResourceSystem& mResources;

    Resource::Loaded<std::shared_ptr<const ESMTerrain::LandObject>> load(
        const ESM::ExteriorCellLocation& cellIndex
    ) const;
};
} // namespace MWWorld
