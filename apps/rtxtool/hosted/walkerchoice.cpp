#include "walkerchoice.hpp"

#include <algorithm>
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
} // namespace

ESM::RefId WalkerChoice::choose(const WalkerSize size, const osg::Vec3f& where) {
    if (!mContent.has_value()) {
        mContent = measure();
    }

    switch (size) {
        case WalkerSize::Smallest:
            return mContent->mSmallest;
        case WalkerSize::Person:
            return mContent->mPerson;
        case WalkerSize::Largest:
            return mContent->mLargest;
        case WalkerSize::LargestHere:
            break;
    }

    // A person, where no creature walks here.
    ESM::RefId largest = mContent->mPerson;
    std::tuple<float, float> widest{};
    std::vector<MWWorld::Ptr> actors;
    MWBase::Environment::get().getMechanicsManager()->getActorsInRange(where, sAboutHere, actors);
    for (const MWWorld::Ptr& actor : actors) {
        if (actor.getType() != ESM::Creature::sRecordId || !isWalker(*actor.get<ESM::Creature>()->mBase)) {
            continue;
        }
        const osg::Vec3f halfExtents = MWBase::Environment::get().getWorld()->getHalfExtents(actor);
        if (const auto wide = sizeOf(halfExtents); wide > widest && isTaken(halfExtents)) {
            widest = wide;
            largest = actor.getCellRef().getRefId();
        }
    }
    return largest;
}

WalkerChoice::Content WalkerChoice::measure() {
    const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
    Resource::ResourceSystem& resources = *MWBase::Environment::get().getResourceSystem();

    // One of its own, which goes with the measuring: the game's is the physics', and a box is all that is kept.
    Resource::BulletShapeManager shapes(
        resources.getVFS(), resources.getSceneManager(), resources.getNifFileManager(), resources.getCacheBudget()
    );

    Content found;
    std::optional<std::tuple<float, float>> narrowest;
    std::optional<std::tuple<float, float>> widest;
    for (const ESM::Creature& creature : store.get<ESM::Creature>()) {
        if (!isWalker(creature)) {
            continue;
        }

        const MWWorld::ManualRef reference(store, creature.mId);
        const MWWorld::Ptr& ptr = reference.getPtr();
        const std::shared_ptr<const Resource::BulletShape> shape
            = MWPhysics::loadActorShape(ptr, ptr.getClass().getCorrectedModel(ptr), shapes, *resources.getVFS());
        if (shape == nullptr) {
            continue;
        }

        const osg::Vec3f halfExtents = MWPhysics::getActorHalfExtents(ptr, *shape);
        if (halfExtents.length2() == 0.0f || !isTaken(halfExtents)) {
            continue;
        }
        const std::tuple<float, float> wide = sizeOf(halfExtents);
        if (!narrowest.has_value() || wide < *narrowest) {
            narrowest = wide;
            found.mSmallest = creature.mId;
        }
        if (!widest.has_value() || wide > *widest) {
            widest = wide;
            found.mLargest = creature.mId;
        }
    }

    const ESM::RefId player = ESM::RefId::stringRefId("Player");
    for (const ESM::NPC& person : store.get<ESM::NPC>()) {
        if (person.mScript.empty() && person.mId != player) {
            found.mPerson = person.mId;
            break;
        }
    }
    return found;
}
} // namespace RtxTool
