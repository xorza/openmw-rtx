#include "terrainsettings.hpp"

#include <memory>

#include <components/settings/values.hpp>

#include "terrainstorage.hpp"

namespace MWRender {
std::unique_ptr<TerrainStorage> makeTerrainStorage(Resource::ResourceSystem& resources, MWWorld::LandManager& lands) {
    const Settings::ShadersCategory& shaders = Settings::shaders();
    return std::make_unique<TerrainStorage>(
        &resources, lands, shaders.mNormalMapPattern.get(), shaders.mNormalHeightMapPattern.get(),
        shaders.mAutoUseTerrainNormalMaps, shaders.mTerrainSpecularMapPattern.get(), shaders.mAutoUseTerrainSpecularMaps
    );
}
} // namespace MWRender
