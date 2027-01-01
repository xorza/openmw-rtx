#include "navigatorcontent.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <exception>
#include <limits>
#include <set>

#include <LinearMath/btTransform.h>

#include <apps/openmw/mwphysics/actorshape.hpp>
#include <apps/openmw/mwphysics/objectcollision.hpp>
#include <components/convert/convert.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/defs.hpp>
#include <components/esm/esmterrain.hpp>
#include <components/esm/util.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/bulletshapemanager.hpp>
#include <components/resource/resourcehelpers.hpp>
#include <components/settings/values.hpp>

#include "cell.hpp"
#include "cellstore.hpp"
#include "class.hpp"
#include "esmstore.hpp"
#include "manualref.hpp"
#include "navigatorplacement.hpp"
#include "ptr.hpp"
#include "store.hpp"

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

/// Both parts of `instance`, each keeping it alive.
Nav::ObjectShape makeNavigatorShape(const std::shared_ptr<const Resource::BulletShapeInstance>& instance) {
    using Shape = std::shared_ptr<const btCollisionShape>;
    return Nav::ObjectShape{
        .mGround = Shape(instance, instance->mCollisionShape.get()),
        .mAvoid
        = instance->mAvoidCollisionShape == nullptr ? Shape() : Shape(instance, instance->mAvoidCollisionShape.get()),
    };
}

/// The creatures and people `list` can bring at any level, with those of the lists it names, a list met twice walked
/// once. What it names that the content has not is passed over, as the game does.
void collectSpawned(const ESMStore& store, const ESM::CreatureLevList& list, std::vector<ESM::RefId>& spawned) {
    std::vector<const ESM::CreatureLevList*> lists{ &list };
    for (std::size_t at = 0; at < lists.size(); ++at) {
        for (const ESM::LevelledListBase::LevelItem& item : lists[at]->mList) {
            switch (store.find(item.mId)) {
                case ESM::REC_CREA:
                case ESM::REC_NPC_:
                    spawned.push_back(item.mId);
                    break;
                case ESM::REC_LEVC: {
                    const ESM::CreatureLevList* const named = store.get<ESM::CreatureLevList>().find(item.mId);
                    if (std::ranges::find(lists, named) == lists.end()) {
                        lists.push_back(named);
                    }
                    break;
                }
                default:
                    break;
            }
        }
    }
}

/// Collects what actors path at, each size once.
class AgentSizes {
public:
    AgentSizes(const Nav::BuildSettings& settings, Resource::BulletShapeManager& shapes, const VFS::Manager& vfs)
        : mSettings(settings)
        , mShapes(shapes)
        , mVfs(vfs) {}

    void add(const Nav::AgentBounds& bounds) {
        if (const std::optional<Nav::AgentVoxels> size = Nav::toVoxels(bounds, mSettings); size.has_value()) {
            mSizes.insert(*size);
        }
    }

    /// The size of `actor`, wherever it stands. One whose model cannot be loaded has none.
    void add(const ConstPtr& actor) {
        try {
            const VFS::Path::Normalized model = getSceneModel(actor);
            if (model.empty()) {
                return;
            }
            const std::shared_ptr<const Resource::BulletShape> shape
                = MWPhysics::loadActorShape(actor, model, mShapes, mVfs);
            if (shape != nullptr) {
                add(MWPhysics::getActorBounds(actor, *shape, Settings::game().mActorCollisionShapeType));
            }
        } catch (const std::exception& e) {
            Log(Debug::Warning) << "The navigation mesh is not prepared for the size of "
                                << actor.getCellRef().getRefId() << ": " << e.what();
        }
    }

    std::vector<Nav::AgentVoxels> get() const { return { mSizes.begin(), mSizes.end() }; }

private:
    const Nav::BuildSettings& mSettings;
    Resource::BulletShapeManager& mShapes;
    const VFS::Manager& mVfs;
    std::set<Nav::AgentVoxels> mSizes;
};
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

void addNavigatorGround(
    Nav::SceneEdit& edit,
    const Cell& cell,
    const float waterLevel,
    const ESM::LandData* const land
) {
    const NavigatorGround ground = makeNavigatorGround(cell, waterLevel, land);
    if (ground.mHeights.has_value()) {
        edit.addHeights(ground.mCell, ground.mCellSize, *ground.mHeights);
    }
    if (ground.mWaterLevel.has_value()) {
        edit.addWater(ground.mCell, ground.mCellSize, *ground.mWaterLevel);
    }
}

VFS::Path::Normalized getSceneModel(const ConstPtr& ptr) {
    if (Resource::isHiddenMarker(ptr.getCellRef().getRefId())) {
        return {};
    }
    return ptr.getClass().getCorrectedModel(ptr);
}

bool standsInNavigator(const Resource::BulletShapeInstance& instance) {
    return instance.mVisualCollisionType == Resource::VisualCollisionType::None;
}

bool addNavigatorObject(
    Nav::SceneEdit& edit,
    const Nav::ObjectId id,
    const ConstPtr& ptr,
    const std::shared_ptr<const Resource::BulletShapeInstance>& instance,
    const btTransform& transform
) {
    if (!standsInNavigator(*instance)) {
        return false;
    }
    edit.add(id, makeNavigatorShape(instance), transform, getNavigatorPlacement(ptr.getCellRef(), ptr.getRefData()));
    return true;
}

void addNavigatorCell(
    Nav::SceneEdit& edit,
    const CellStore& cell,
    const ESM::LandData* const land,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
) {
    assert(cell.getState() == CellStore::State_Loaded);
    addNavigatorGround(edit, *cell.getCell(), cell.getWaterLevel(), land);

    cell.forEachConst([&](const ConstPtr& ptr) {
        if (ptr.mRef->isDeleted() || !ptr.getRefData().isEnabled()) {
            return true;
        }
        try {
            const VFS::Path::Normalized model = getSceneModel(ptr);
            if (model.empty()) {
                return true;
            }
            const std::optional<MWPhysics::ObjectCollision> collision
                = MWPhysics::loadObjectCollision(ptr, model, shapes, vfs);
            if (!collision.has_value()) {
                return true;
            }
            // As `MWPhysics::Object` scales and places it.
            const float scale = ptr.getCellRef().getScale();
            collision->mShape->setLocalScaling(btVector3(scale, scale, scale));
            const btTransform transform(
                Convert::toBullet(Convert::makeOsgQuat(ptr.getRefData().getPosition())),
                Convert::toBullet(Convert::toOsg(ptr.getRefData().getWorldPosition().fromOrigin()))
            );
            addNavigatorObject(edit, Nav::ObjectId(ptr.mRef), ptr, collision->mShape, transform);
        } catch (const std::exception& e) {
            Log(Debug::Warning) << "The navigation mesh is prepared without " << ptr.getCellRef().getRefId() << ": "
                                << e.what();
        }
        return true;
    });
}

std::vector<Nav::AgentVoxels> collectAgentSizes(
    const CellStore& interior,
    const ESMStore& store,
    const Nav::BuildSettings& settings,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
) {
    assert(interior.getState() == CellStore::State_Loaded);
    AgentSizes sizes(settings, shapes, vfs);
    sizes.add(getDefaultAgentBounds());

    std::vector<ESM::RefId> spawned;
    interior.forEachConst([&](const ConstPtr& ptr) {
        if (ptr.mRef->isDeleted() || !ptr.getRefData().isEnabled()) {
            return true;
        }
        if (ptr.getClass().isActor()) {
            sizes.add(ptr);
        } else if (ptr.getType() == ESM::CreatureLevList::sRecordId) {
            spawned.clear();
            collectSpawned(store, *ptr.get<ESM::CreatureLevList>()->mBase, spawned);
            for (const ESM::RefId& id : spawned) {
                // As the list's class brings it (`MWClass::CreatureLevList`).
                const ManualRef actor(store, id);
                actor.getPtr().getCellRef().setScale(ptr.getCellRef().getScale());
                sizes.add(actor.getPtr());
            }
        }
        return true;
    });
    return sizes.get();
}

Nav::AgentBounds getDefaultAgentBounds() {
    return Nav::AgentBounds{
        .mShapeType = Settings::game().mActorCollisionShapeType,
        .mHalfExtents = Convert::toOsg(Settings::game().mDefaultActorPathfindHalfExtents.get()),
    };
}
} // namespace MWWorld
