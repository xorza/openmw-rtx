#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <osg/Vec2i>

#include <components/nav/scene/scene.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/vfs/pathutil.hpp>

namespace ESM {
class LandData;
}

namespace Resource {
class BulletShapeInstance;
class BulletShapeManager;
} // namespace Resource

namespace VFS {
class Manager;
}

class btTransform;

namespace MWWorld {
class Cell;
class CellStore;
class ConstPtr;
class ESMStore;

/// The ground and the water a cell puts into the navigation mesh.
struct NavigatorGround {
    osg::Vec2i mCell;
    /// The largest there is for an interior, whose water lies everywhere.
    std::int32_t mCellSize = 0;
    /// None indoors, nor where a cell has no land.
    std::optional<Nav::HeightfieldShape> mHeights;
    std::optional<float> mWaterLevel;
};

/// The heights are a view of `land`, which is null for a cell with no heights of its own.
NavigatorGround makeNavigatorGround(const Cell& cell, float waterLevel, const ESM::LandData* land);

/// Puts `makeNavigatorGround` in, whose heights stay a view of `land`.
void addNavigatorGround(Nav::SceneEdit& edit, const Cell& cell, float waterLevel, const ESM::LandData* land);

/// The model `ptr` is drawn as and collides with, empty for a marker the game hides.
VFS::Path::Normalized getSceneModel(const ConstPtr& ptr);

/// Whether what collides with `instance` stands in the mesh: actors walk through a shape made for the eye or the camera
/// alone, a door's as well.
bool standsInNavigator(const Resource::BulletShapeInstance& instance);

/// Puts `ptr` in under `id`, which collides with `instance` at `transform`, and says whether it stands in the mesh.
bool addNavigatorObject(
    Nav::SceneEdit& edit,
    Nav::ObjectId id,
    const ConstPtr& ptr,
    const std::shared_ptr<const Resource::BulletShapeInstance>& instance,
    const btTransform& transform
);

/// Puts in all that `cell`, which is loaded, holds before anything in it moved, as the game does when it loads it. What
/// cannot be loaded is told and left out.
void addNavigatorCell(
    Nav::SceneEdit& edit,
    const CellStore& cell,
    const ESM::LandData* land,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
);

/// The size everyone paths at outdoors.
Nav::AgentBounds getDefaultAgentBounds();

/// Each size an actor of `interior`, which is loaded, paths at, in order and once: the one of outdoors, those placed
/// there, and all that its lists can bring at any level. Leaves out what the navigator does not take.
std::vector<Nav::AgentVoxels> collectAgentSizes(
    const CellStore& interior,
    const ESMStore& store,
    const Nav::BuildSettings& settings,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
);
} // namespace MWWorld
