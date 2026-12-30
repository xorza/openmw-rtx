#include "walkerchoice.hpp"

#include <algorithm>
#include <cassert>
#include <memory>
#include <tuple>
#include <vector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwphysics/actorshape.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/manualref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/detournavigator/agentbounds.hpp>
#include <components/detournavigator/makenavmesh.hpp>
#include <components/detournavigator/navigator.hpp>
#include <components/detournavigator/settings.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/bulletshapemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/settings/values.hpp>

namespace RtxTool {
namespace {
/// How far about the run the largest of a place is looked for: an exterior cell.
constexpr float sAboutHere = 8192.0f;

/// What walkers are told apart by: the width first, which is what a gap lets through.
std::tuple<float, float> sizeOf(const osg::Vec3f& halfExtents) {
    return { std::max(halfExtents.x(), halfExtents.y()), halfExtents.z() };
}

bool isWalker(const ESM::Creature& creature) {
    return creature.mScript.empty() && !creature.mModel.empty()
        && (creature.mFlags & (ESM::Creature::Walks | ESM::Creature::Bipedal)) != 0
        && (creature.mFlags & ESM::Creature::Flies) == 0;
}

bool isTaken(const osg::Vec3f& halfExtents) {
    const DetourNavigator::Navigator& navigator = *MWBase::Environment::get().getWorld()->getNavigator();
    return DetourNavigator::isSupportedAgentBounds(
        navigator.getSettings().mRecast,
        DetourNavigator::AgentBounds{
            .mShapeType = Settings::game().mActorCollisionShapeType, .mHalfExtents = halfExtents }
    );
}

/// Shapes of its own, which go with the measuring: the game's are the physics', and a box is all that is kept.
Resource::BulletShapeManager makeShapes() {
    Resource::ResourceSystem& resources = *MWBase::Environment::get().getResourceSystem();
    return Resource::BulletShapeManager(
        resources.getVFS(), resources.getSceneManager(), resources.getNifFileManager(), resources.getCacheBudget()
    );
}

/// The actor of `id` and its size, or nothing where it has no shape or none the navigator takes.
std::optional<WalkerChoice::Chosen> sizeUp(const ESM::RefId& id, Resource::BulletShapeManager& shapes) {
    const MWWorld::ManualRef reference(*MWBase::Environment::get().getESMStore(), id);
    const MWWorld::Ptr& ptr = reference.getPtr();
    const std::shared_ptr<const Resource::BulletShape> shape = MWPhysics::loadActorShape(
        ptr, ptr.getClass().getCorrectedModel(ptr), shapes, *MWBase::Environment::get().getResourceSystem()->getVFS()
    );
    if (shape == nullptr) {
        return std::nullopt;
    }
    const osg::Vec3f halfExtents = MWPhysics::getActorHalfExtents(ptr, *shape);
    if (halfExtents.length2() == 0.0f || !isTaken(halfExtents)) {
        return std::nullopt;
    }
    return WalkerChoice::Chosen{ .mId = id, .mHalfExtents = halfExtents };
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

std::optional<WalkerChoice::Chosen> WalkerChoice::chooseLargestAbout(const osg::Vec3f& where) {
    std::optional<Chosen> largest;
    std::vector<MWWorld::Ptr> actors;
    MWBase::Environment::get().getMechanicsManager()->getActorsInRange(where, sAboutHere, actors);
    for (const MWWorld::Ptr& actor : actors) {
        if (actor.getType() != ESM::Creature::sRecordId || !isWalker(*actor.get<ESM::Creature>()->mBase)) {
            continue;
        }
        const osg::Vec3f halfExtents = MWBase::Environment::get().getWorld()->getHalfExtents(actor);
        if (isTaken(halfExtents) && (!largest.has_value() || sizeOf(halfExtents) > sizeOf(largest->mHalfExtents))) {
            largest = Chosen{ .mId = actor.getCellRef().getRefId(), .mHalfExtents = halfExtents };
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
        const std::tuple<float, float> size = sizeOf(chosen->mHalfExtents);
        if (!found.mSmallest.has_value() || size < sizeOf(found.mSmallest->mHalfExtents)) {
            found.mSmallest = chosen;
        }
        if (!found.mLargest.has_value() || size > sizeOf(found.mLargest->mHalfExtents)) {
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
