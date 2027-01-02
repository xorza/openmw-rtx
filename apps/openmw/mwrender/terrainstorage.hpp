#pragma once

#include <cstdint>
#include <memory>

#include <components/esmterrain/storage.hpp>
#include <components/resource/resourcesystem.hpp>

namespace MWWorld {
class LandManager;
}

namespace MWRender {

/// @brief Connects the ESM Store used in OpenMW with the ESMTerrain storage.
class TerrainStorage : public ESMTerrain::Storage {
public:
    /// @param lands outlives this.
    TerrainStorage(
        Resource::ResourceSystem* resourceSystem,
        MWWorld::LandManager& lands,
        std::string_view normalMapPattern = {},
        std::string_view normalHeightMapPattern = {},
        bool autoUseNormalMaps = false,
        std::string_view specularMapPattern = {},
        bool autoUseSpecularMaps = false
    );

    std::shared_ptr<const ESMTerrain::LandObject> getLand(ESM::ExteriorCellLocation cellLocation) override;
    const VFS::Path::Normalized* getLandTexture(std::uint16_t index, std::int32_t plugin) override;

    const ESM4::LandTexture* getEsm4LandTexture(ESM::RefId ltexId) const override;
    const ESM4::TextureSet* getEsm4TextureSet(ESM::RefId txstId) const override;
    Bgsm::MaterialFilePtr getEsm4Material(VFS::Path::NormalizedView path) const override;

    bool hasData(ESM::ExteriorCellLocation cellLocation) override;

    /// Get bounds of the whole terrain in cell units
    void getBounds(float& minX, float& maxX, float& minY, float& maxY, ESM::RefId worldspace) override;

private:
    MWWorld::LandManager& mLands;
    Resource::ResourceSystem* mResourceSystem;
};

} // namespace MWRender
