#include "navigatorcontent.hpp"

#include <limits>

#include <components/esm/esmterrain.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadland.hpp>
#include <components/misc/convert.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/settings/values.hpp>

#include "cell.hpp"
#include "class.hpp"
#include "ptr.hpp"

namespace MWWorld {
namespace {
std::optional<Nav::HeightfieldShape> makeHeights(const ESM::RefId worldspace, const ESM::LandData* const land) {
    if (land != nullptr) {
        return Nav::HeightfieldSurface{
            .mHeights = land->getHeights().data(),
            .mSize = static_cast<std::size_t>(land->getLandSize()),
        };
    }
    if (ESM::isEsm4Ext(worldspace)) {
        return std::nullopt;
    }
    return Nav::HeightfieldPlane{ static_cast<float>(ESM::Land::DEFAULT_HEIGHT) };
}
} // namespace

NavigatorGround makeNavigatorGround(const Cell& cell, const float waterLevel, const ESM::LandData* const land) {
    if (!cell.isExterior()) {
        return NavigatorGround{
            .mCell = osg::Vec2i(cell.getGridX(), cell.getGridY()),
            .mCellSize = std::numeric_limits<std::int32_t>::max(),
            .mHeights = std::nullopt,
            .mWaterLevel = cell.hasWater() ? std::optional(waterLevel) : std::nullopt,
        };
    }
    const std::optional<Nav::HeightfieldShape> heights = makeHeights(cell.getWorldSpace(), land);
    return NavigatorGround{
        .mCell = osg::Vec2i(cell.getGridX(), cell.getGridY()),
        .mCellSize = ESM::getCellSize(cell.getWorldSpace()),
        .mHeights = heights,
        .mWaterLevel = heights.has_value() ? std::optional(waterLevel) : std::nullopt,
    };
}

VFS::Path::Normalized getSceneModel(const ConstPtr& ptr) {
    if (Misc::ResourceHelpers::isHiddenMarker(ptr.getCellRef().getRefId())) {
        return {};
    }
    return ptr.getClass().getCorrectedModel(ptr);
}

bool standsInNavMesh(const Resource::BulletShape& shape) {
    return shape.mVisualCollisionType == Resource::VisualCollisionType::None;
}

Nav::ObjectShape makeNavigatorShape(const std::shared_ptr<const Resource::BulletShapeInstance>& instance) {
    using Shape = std::shared_ptr<const btCollisionShape>;
    return Nav::ObjectShape{
        .mGround = Shape(instance, instance->mCollisionShape.get()),
        .mAvoid
        = instance->mAvoidCollisionShape == nullptr ? Shape() : Shape(instance, instance->mAvoidCollisionShape.get()),
    };
}

Nav::AgentBounds getDefaultAgentBounds() {
    return Nav::AgentBounds{
        .mShapeType = Settings::game().mActorCollisionShapeType,
        .mHalfExtents = Misc::Convert::toOsg(Settings::game().mDefaultActorPathfindHalfExtents.get()),
    };
}
} // namespace MWWorld
