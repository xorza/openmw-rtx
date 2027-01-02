#pragma once

#include <memory>

namespace Resource {
class ResourceSystem;
}

namespace MWWorld {
class LandManager;
}

namespace MWRender {
class TerrainStorage;

/// The game's terrain storage, as `[Shaders]` names its maps: the one place the five settings are read for it,
/// so the storage the content's preparation asks its layers of follows the rule the game's ground is made with.
std::unique_ptr<TerrainStorage> makeTerrainStorage(Resource::ResourceSystem& resources, MWWorld::LandManager& lands);
} // namespace MWRender
