#include "walkerchoice.hpp"

#include <algorithm>
#include <cassert>
#include <memory>
#include <tuple>
#include <vector>

#include <osg/Vec3f>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwphysics/actorshape.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/manualref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/convert/convert.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/navigator/settings.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/bulletshapemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/settings/values.hpp>

namespace RtxTool {
namespace {
/// How far about the run the largest of a place is looked for: an exterior cell.
constexpr float sAboutHere = 8192.0f;

/// What walkers are told apart by: the width first, which is what a gap lets through.
std::tuple<float, float> sizeOf(const WalkerChoice::Chosen& chosen) {
    const osg::Vec3f& halfExtents = chosen.mBounds.mHalfExtents;
    return { std::max(halfExtents.x(), halfExtents.y()), halfExtents.z() };
}

bool isWalker(const ESM::Creature& creature) {
    return creature.mScript.empty() && !creature.mModel.empty()
        && (creature.mFlags & (ESM::Creature::Walks | ESM::Creature::Bipedal)) != 0
        && (creature.mFlags & ESM::Creature::Flies) == 0;
}

bool isTaken(const Nav::AgentBounds& bounds) {
    const Nav::Navigator& navigator = *MWBase::Environment::get().getWorld()->getNavigator();
    return Nav::toVoxels(bounds, navigator.getSettings().mRecast).has_value();
}

/// Shapes of its own, which go with the measuring: the game's are the physics', and a box is all that is kept.
Resource::BulletShapeManager makeShapes() {
    Resource::ResourceSystem& resources = *MWBase::Environment::get().getResourceSystem();
    return Resource::BulletShapeManager(
        resources.getVFS(), resources.getSceneManager(), resources.getNifFileManager(), resources.getCacheBudget()
    );
}

/// The actor `ptr` and its size, or nothing where it has no shape or none the navigator takes.
std::optional<WalkerChoice::Chosen> sizeUp(const MWWorld::ConstPtr& ptr, Resource::BulletShapeManager& shapes) {
    const std::shared_ptr<const Resource::BulletShape> shape = MWPhysics::loadActorShape(
        ptr, ptr.getClass().getCorrectedModel(ptr), shapes, *MWBase::Environment::get().getResourceSystem()->getVFS()
    );
    if (shape == nullptr) {
        return std::nullopt;
    }
    const Nav::AgentBounds bounds = MWPhysics::getActorBounds(ptr, *shape, Settings::game().mActorCollisionShapeType);
    if (!isTaken(bounds)) {
        return std::nullopt;
    }
    return WalkerChoice::Chosen{ .mId = ptr.getCellRef().getRefId(), .mBounds = bounds };
}

/// As `sizeUp`, of one of `id` that stands nowhere.
std::optional<WalkerChoice::Chosen> sizeUp(const ESM::RefId& id, Resource::BulletShapeManager& shapes) {
    const MWWorld::ManualRef reference(*MWBase::Environment::get().getESMStore(), id);
    return sizeUp(reference.getPtr(), shapes);
}
} // namespace

std::optional<WalkerChoice::Chosen> WalkerChoice::choose(const WalkerSize size) {
    assert(size != WalkerSize::LargestHere);
    if (!mContent.has_value()) {
        mContent = measure();
    }
    return size == WalkerSize::Smallest ? mContent->mSmallest
        : size == WalkerSize::Person    ? mContent->mPerson
                                        : mContent->mLargest;
}

std::optional<WalkerChoice::Chosen> WalkerChoice::choose(const std::string_view walker) {
    if (const std::optional<WalkerSize> size = walkerNamed(walker); size.has_value()) {
        return choose(*size);
    }

    const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
    const ESM::RefId id = ESM::RefId::stringRefId(walker);
    if (store.get<ESM::Creature>().search(id) == nullptr && store.get<ESM::NPC>().search(id) == nullptr) {
        return std::nullopt;
    }
    Resource::BulletShapeManager shapes = makeShapes();
    return sizeUp(id, shapes);
}

std::optional<WalkerChoice::Chosen> WalkerChoice::chooseLargestAbout(const glm::vec3& where) {
    Resource::BulletShapeManager shapes = makeShapes();
    std::optional<Chosen> largest;
    std::vector<MWWorld::Ptr> actors;
    MWBase::Environment::get().getMechanicsManager()->getActorsInRange(Convert::toOsg(where), sAboutHere, actors);
    for (const MWWorld::Ptr& actor : actors) {
        if (actor.getType() != ESM::Creature::sRecordId || !isWalker(*actor.get<ESM::Creature>()->mBase)) {
            continue;
        }
        const std::optional<Chosen> chosen = sizeUp(actor, shapes);
        if (chosen.has_value() && (!largest.has_value() || sizeOf(*chosen) > sizeOf(*largest))) {
            largest = chosen;
        }
    }
    return largest.has_value() ? largest : choose(WalkerSize::Person);
}

WalkerChoice::Content WalkerChoice::measure() {
    const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
    Resource::BulletShapeManager shapes = makeShapes();

    Content found;
    for (const ESM::Creature& creature : store.get<ESM::Creature>()) {
        if (!isWalker(creature)) {
            continue;
        }
        const std::optional<Chosen> chosen = sizeUp(creature.mId, shapes);
        if (!chosen.has_value()) {
            continue;
        }
        const std::tuple<float, float> size = sizeOf(*chosen);
        if (!found.mSmallest.has_value() || size < sizeOf(*found.mSmallest)) {
            found.mSmallest = chosen;
        }
        if (!found.mLargest.has_value() || size > sizeOf(*found.mLargest)) {
            found.mLargest = chosen;
        }
    }

    const ESM::RefId player = ESM::RefId::stringRefId("Player");
    for (const ESM::NPC& person : store.get<ESM::NPC>()) {
        if (person.mScript.empty() && person.mId != player) {
            found.mPerson = sizeUp(person.mId, shapes);
            if (found.mPerson.has_value()) {
                break;
            }
        }
    }
    return found;
}
} // namespace RtxTool
