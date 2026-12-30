#pragma once

#include <cstdint>
#include <memory>
#include <optional>

#include <osg/Vec2i>

#include <components/nav/scene/scene.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/vfs/pathutil.hpp>

namespace ESM {
class LandData;
}

namespace Resource {
class BulletShapeInstance;
struct BulletShape;
} // namespace Resource

namespace MWWorld {
class Cell;
class ConstPtr;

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

/// The model `ptr` is drawn as and collides with, empty for a marker the game hides.
VFS::Path::Normalized getSceneModel(const ConstPtr& ptr);

/// Whether an object that collides with `shape` stands in the mesh. Actors walk through a shape made for the eye or
/// the camera alone, a door's as well.
bool standsInNavMesh(const Resource::BulletShape& shape);

/// Both parts of `instance`, each keeping it alive.
Nav::ObjectShape makeNavigatorShape(const std::shared_ptr<const Resource::BulletShapeInstance>& instance);

/// The size everyone paths at outdoors.
Nav::AgentBounds getDefaultAgentBounds();
} // namespace MWWorld
