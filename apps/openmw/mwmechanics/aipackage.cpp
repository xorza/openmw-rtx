#include "aipackage.hpp"

#include <algorithm>
#include <array>

#include <osg/Quat>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/luamanager.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwphysics/raycasting.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/containerstore.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <components/esm/coordinateconverter.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadland.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/settings/values.hpp>

#include "actorutil.hpp"
#include "movement.hpp"
#include "pathgrid.hpp"
#include "steering.hpp"

namespace {
float divOrMax(float dividend, float divisor) {
    return divisor == 0 ? std::numeric_limits<float>::max() * std::numeric_limits<float>::epsilon()
                        : dividend / divisor;
}

float getPointTolerance(float speed, float duration, const osg::Vec3f& halfExtents) {
    const float actorTolerance = 2 * speed * duration + 1.2f * std::max(halfExtents.x(), halfExtents.y());
    return std::max(MWMechanics::MIN_TOLERANCE, actorTolerance);
}

bool canOpenDoors(const MWWorld::Ptr& ptr) {
    return ptr.getClass().isBipedal(ptr) || ptr.getClass().hasInventoryStore(ptr);
}
} // namespace

MWMechanics::AiPackage::AiPackage(AiPackageTypeId typeId, const Options& options)
    : mTypeId(typeId)
    , mOptions(options)
    , mReaction(MWBase::Environment::get().getWorld()->getPrng()) {}

MWWorld::Ptr MWMechanics::AiPackage::getTarget() const {
    if (mTargetActor.isSet()) {
        return MWBase::Environment::get().getWorldModel()->getPtr(mTargetActor);
    }
    if (mTargetActorRefId.empty() || mTargetNotFound) {
        return {};
    }
    MWWorld::Ptr ptr = MWBase::Environment::get().getWorld()->searchPtr(mTargetActorRefId, false);
    if (ptr.isEmpty()) {
        mTargetNotFound = true;
    } else {
        MWBase::Environment::get().getWorldModel()->registerPtr(ptr);
        mTargetActor = ptr.getCellRef().getRefNum();
    }
    return ptr;
}

bool MWMechanics::AiPackage::targetIs(const MWWorld::Ptr& ptr) const {
    if (ptr.isEmpty()) {
        return getTarget() == ptr;
    }
    if (mTargetActor.isSet()) {
        return ptr.getCellRef().getRefNum() == mTargetActor;
    }
    if (ptr.getCellRef().getRefId() != mTargetActorRefId) {
        return false;
    }
    return getTarget() == ptr;
}

void MWMechanics::AiPackage::reset() {
    // reset all members
    mReaction.reset();
    mIsShortcutting = false;
    mShortcutProhibited = false;
    mShortcutFailPos = osg::Vec3f();
    mTargetNotFound = false;

    mPathFinder.clearPath();
    mObstacleCheck.clear();
}

bool MWMechanics::AiPackage::pathTo(
    const MWWorld::Ptr& actor,
    const osg::Vec3f& dest,
    float duration,
    MWWorld::MovementDirectionFlags supportedMovementDirections,
    float destTolerance,
    float endTolerance,
    Nav::Reach reach
) {
    const MWMechanics::TimerStatus timerStatus = mReaction.update(duration);

    const osg::Vec3f position = actor.getRefData().getPosition().asVec3(); // position of the actor
    MWBase::World* world = MWBase::Environment::get().getWorld();
    const Nav::AgentBounds agentBounds = world->getPathfindingAgentBounds(actor);

    /// Stops the actor when it gets too close to a unloaded cell or when the actor is playing a scripted animation
    //... At current time, the first test is unnecessary. AI shuts down when actor is more than
    //... "actors processing range" setting value units from player, and exterior cells are 8192 units long and wide.
    //... But AI processing distance may increase in the future.
    if (isNearInactiveCell(position)
        || MWBase::Environment::get().getMechanicsManager()->checkScriptedAnimationPlaying(actor)) {
        actor.getClass().getMovementSettings(actor).mPosition[0] = 0;
        actor.getClass().getMovementSettings(actor).mPosition[1] = 0;
        return false;
    }

    mLastDestinationTolerance = destTolerance;

    const float distToTarget = distance(position, dest);
    const bool isDestReached = (distToTarget <= destTolerance);
    const bool actorCanMoveByZ = canActorMoveByZAxis(actor);

    if (!isDestReached && timerStatus == MWMechanics::TimerStatus::Elapsed) {
        if (canOpenDoors(actor)) {
            openDoors(actor);
        }

        const bool wasShortcutting = mIsShortcutting;
        bool destInLOS = false;

        // Prohibit shortcuts for AiWander, if the actor can not move in 3 dimensions.
        mIsShortcutting = actorCanMoveByZ
            && shortcutPath(position, dest, actor, &destInLOS, actorCanMoveByZ); // try to shortcut first

        if (!mIsShortcutting) {
            if (wasShortcutting || doesPathNeedRecalc(dest, actor)) // if need to rebuild path
            {
                lookForPath(actor, dest, endTolerance, reach);
                mRotateOnTheRunChecks = 3;

                // give priority to go directly on target if there is minimal opportunity
                if (destInLOS && mPathFinder.getPath().size() > 1) {
                    // get point just before dest
                    auto pPointBeforeDest = mPathFinder.getPath().rbegin() + 1;

                    // if start point is closer to the target then last point of path (excluding target itself) then go
                    // straight on the target
                    if (distance(position, dest) <= distance(dest, *pPointBeforeDest)) {
                        mPathFinder.buildStraightPath(dest);
                    }
                }
            }

            if (!mPathFinder.getPath().empty()) // Path has points in it
            {
                const osg::Vec3f& lastPos = mPathFinder.getPath().back(); // Get the end of the proposed path

                if (distance(dest, lastPos) > 100) { // End of the path is far from the destination
                    // Adds the final destination to the path, to try to get to where you want to go
                    mPathFinder.extendStraightTo(dest);
                }
            }
        }
    }

    const float pointTolerance
        = getPointTolerance(actor.getClass().getMaxSpeed(actor), duration, world->getHalfExtents(actor));

    const bool smoothMovement = Settings::game().mSmoothMovement;

    PathFinder::UpdateFlags updateFlags{};

    if (actorCanMoveByZ) {
        updateFlags |= PathFinder::UpdateFlag_CanMoveByZ;
    }
    if (timerStatus == MWMechanics::TimerStatus::Elapsed && smoothMovement) {
        updateFlags |= PathFinder::UpdateFlag_ShortenIfAlmostStraight;
    }
    if (timerStatus == MWMechanics::TimerStatus::Elapsed) {
        updateFlags |= PathFinder::UpdateFlag_RemoveLoops;
    }

    mPathFinder.update(position, pointTolerance, DEFAULT_TOLERANCE, updateFlags, agentBounds, getNavigatorFlags(actor));

    if (isDestReached || mPathFinder.checkPathCompleted()) // if path is finished
    {
        // turn to destination point
        zTurn(actor, getZAngleToPoint(position, dest));
        smoothTurn(actor, getXAngleToPoint(position, dest), 0);
        mPathFinder.setArrived(true);
        return true;
    }
    if (mPathFinder.getPath().empty()) {
        return false;
    }

    mPathFinder.setArrived(false);

    if (mRotateOnTheRunChecks == 0
        || isReachableRotatingOnTheRun(
            actor, *mPathFinder.getPath().begin()
        )) // to prevent circling around a path point
    {
        actor.getClass().getMovementSettings(actor).mPosition[1] = 1; // move to the target
        if (mRotateOnTheRunChecks > 0) {
            mRotateOnTheRunChecks--;
        }
    }

    // turn to next path point by X,Z axes
    float zAngleToNext = mPathFinder.getZAngleToNext(position.x(), position.y());
    zTurn(actor, zAngleToNext);
    smoothTurn(actor, mPathFinder.getXAngleToNext(position.x(), position.y(), position.z()), 0);

    const auto destination = getNextPathPoint(dest);
    mObstacleCheck.update(
        position, actor.getClass().getCurrentSpeed(actor), destination, duration, supportedMovementDirections
    );

    if (smoothMovement) {
        const float smoothTurnReservedDist = 150;
        auto& movement = actor.getClass().getMovementSettings(actor);
        float distToNextSqr = osg::Vec2f(destination.x() - position.x(), destination.y() - position.y()).length2();
        float diffAngle = zAngleToNext - actor.getRefData().getPosition().rot[2];
        if (std::cos(diffAngle) < -0.1) {
            movement.mPosition[0] = movement.mPosition[1] = 0;
        } else if (distToNextSqr > smoothTurnReservedDist
                * smoothTurnReservedDist) { // Go forward (and slowly turn towards the next path point)
            movement.mPosition[0] = 0;
            movement.mPosition[1] = 1;
        } else { // Next path point is near, so use diagonal movement to follow the path precisely.
            movement.mPosition[0] = std::sin(diffAngle);
            movement.mPosition[1] = std::max(std::cos(diffAngle), 0.f);
        }
    }

    // handle obstacles on the way
    evadeObstacles(actor);

    return false;
}

namespace {
/// The open door whose leaf stands between the actor's body and `nextPathPoint`, or an empty pointer. The path
/// leaves doors out, so it leads through a leaf that was swung across it, the actor's own doing or not.
/// Never one that is locked or trapped, which `openDoors` leaves alone too.
MWWorld::Ptr getOpenDoorInTheWay(const MWWorld::Ptr& actor, const osg::Vec3f& nextPathPoint) {
    const MWBase::World& world = *MWBase::Environment::get().getWorld();
    const osg::Vec3f halfExtents = world.getHalfExtents(actor);
    const osg::Vec3f middle(0, 0, halfExtents.z());
    const osg::Vec3f position = actor.getRefData().getPosition().asVec3();

    osg::Vec3f ahead = nextPathPoint - position;
    ahead.z() = 0;
    ahead.normalize();
    // A leaf that only the actor's shoulder meets holds it as well.
    const osg::Vec3f shoulder = osg::Vec3f(-ahead.y(), ahead.x(), 0) * std::max(halfExtents.x(), halfExtents.y());

    const float reach = world.getMaxActivationDistance();
    MWWorld::Ptr found;
    actor.getCell()->forEachType<ESM::Door>([&](const MWWorld::Ptr& door) {
        const MWWorld::CellRef& ref = door.getCellRef();
        const bool isOpen = door.getRefData().getPosition().rot[2] != ref.getPosition().rot[2];
        if (!isOpen || !door.getRefData().isEnabled() || ref.getCount() == 0 || ref.getTeleport() || ref.isLocked()
            || !ref.getTrap().empty() || door.getClass().getDoorState(door) != MWWorld::DoorState::Idle
            || (door.getRefData().getPosition().asVec3() - position).length2() > reach * reach) {
            return true;
        }
        const bool isInTheWay = std::ranges::any_of(std::array{ -1.f, 0.f, 1.f }, [&](const float side) {
            const osg::Vec3f offset = middle + shoulder * side;
            return world.hasCollisionWithDoor(door, position + offset, nextPathPoint + offset);
        });
        if (isInTheWay) {
            found = door;
        }
        return !isInTheWay;
    });
    return found;
}
} // namespace

void MWMechanics::AiPackage::evadeObstacles(const MWWorld::Ptr& actor) {
    // check if stuck due to obstacles
    if (!mObstacleCheck.isEvading()) {
        return;
    }

    // first check if obstacle is a door
    float distance = MWBase::Environment::get().getWorld()->getMaxActivationDistance();
    const MWWorld::Ptr door = getNearbyDoor(actor, distance);
    if (!door.isEmpty() && canOpenDoors(actor)) {
        openDoors(actor);
        return;
    }

    // An open one is closed, and the actor steps aside meanwhile, as its leaf swings back over where it stands.
    if (canOpenDoors(actor) && getTypeId() != AiPackageTypeId::Wander && !mPathFinder.getPath().empty()) {
        if (const MWWorld::Ptr open = getOpenDoorInTheWay(actor, mPathFinder.getPath().front()); !open.isEmpty()) {
            MWBase::Environment::get().getLuaManager()->objectActivated(open, actor);
        }
    }
    mObstacleCheck.takeEvasiveAction(actor.getClass().getMovementSettings(actor));
}

namespace {
bool isDoorOnTheWay(const MWWorld::Ptr& actor, const MWWorld::Ptr& door, const osg::Vec3f& nextPathPoint) {
    const auto world = MWBase::Environment::get().getWorld();
    const auto halfExtents = world->getHalfExtents(actor);
    const auto position = actor.getRefData().getPosition().asVec3() + osg::Vec3f(0, 0, halfExtents.z());
    const auto destination = nextPathPoint + osg::Vec3f(0, 0, halfExtents.z());

    return world->hasCollisionWithDoor(door, position, destination);
}
} // namespace

void MWMechanics::AiPackage::openDoors(const MWWorld::Ptr& actor) {
    // note: AiWander currently does not open doors
    if (getTypeId() == AiPackageTypeId::Wander) {
        return;
    }

    if (mPathFinder.getPathSize() == 0) {
        return;
    }

    float distance = MWBase::Environment::get().getWorld()->getMaxActivationDistance();
    const MWWorld::Ptr door = getNearbyDoor(actor, distance);
    if (door == MWWorld::Ptr()) {
        return;
    }

    if (!door.getCellRef().getTeleport() && door.getClass().getDoorState(door) == MWWorld::DoorState::Idle) {
        if (!isDoorOnTheWay(actor, door, mPathFinder.getPath().front())) {
            return;
        }

        if (door.getCellRef().getTrap().empty() && !door.getCellRef().isLocked()) {
            MWBase::Environment::get().getLuaManager()->objectActivated(door, actor);
            return;
        }

        const ESM::RefId& keyId = door.getCellRef().getKey();
        if (keyId.empty()) {
            return;
        }

        MWWorld::ContainerStore& invStore = actor.getClass().getContainerStore(actor);
        MWWorld::Ptr keyPtr = invStore.search(keyId);

        if (!keyPtr.isEmpty()) {
            MWBase::Environment::get().getLuaManager()->objectActivated(door, actor);
        }
    }
}

const MWMechanics::PathgridGraph& MWMechanics::AiPackage::getPathGridGraph(const ESM::Pathgrid* pathgrid) const {
    if (!pathgrid || pathgrid->mPoints.empty()) {
        return PathgridGraph::sEmpty;
    }
    // static cache is OK for now, pathgrids can never change during runtime
    static std::map<const ESM::Pathgrid*, std::unique_ptr<MWMechanics::PathgridGraph>> cache;
    auto found = cache.find(pathgrid);
    if (found == cache.end()) {
        found = cache.emplace(pathgrid, std::make_unique<MWMechanics::PathgridGraph>(*pathgrid)).first;
    }
    return *found->second.get();
}

bool MWMechanics::AiPackage::shortcutPath(
    const osg::Vec3f& startPoint,
    const osg::Vec3f& endPoint,
    const MWWorld::Ptr& actor,
    bool* destInLOS,
    bool isPathClear
) {
    if (!mShortcutProhibited || (mShortcutFailPos - startPoint).length() >= PATHFIND_SHORTCUT_RETRY_DIST) {
        // check if target is clearly visible
        isPathClear
            = !MWBase::Environment::get()
                   .getWorld()
                   ->getRayCasting()
                   ->castRay(startPoint, endPoint, MWPhysics::CollisionType_World | MWPhysics::CollisionType_Door)
                   .mHit;

        if (destInLOS != nullptr) {
            *destInLOS = isPathClear;
        }

        if (!isPathClear) {
            return false;
        }

        // check if an actor can move along the shortcut path
        isPathClear = checkWayIsClearForActor(startPoint, endPoint, actor);
    }

    if (isPathClear) // can shortcut the path
    {
        mPathFinder.buildStraightPath(endPoint);
        return true;
    }

    return false;
}

bool MWMechanics::AiPackage::checkWayIsClearForActor(
    const osg::Vec3f& startPoint,
    const osg::Vec3f& endPoint,
    const MWWorld::Ptr& actor
) {
    if (canActorMoveByZAxis(actor)) {
        return true;
    }

    const float actorSpeed = actor.getClass().getMaxSpeed(actor);
    const float maxAvoidDist
        = AI_REACTION_TIME * actorSpeed + actorSpeed / getAngularVelocity(actorSpeed) * 2; // *2 - for reliability
    const float distToTarget = osg::Vec2f(endPoint.x(), endPoint.y()).length();

    const float offsetXY = distToTarget > maxAvoidDist * 1.5 ? maxAvoidDist : maxAvoidDist / 2;

    // update shortcut prohibit state
    if (checkWayIsClear(startPoint, endPoint, offsetXY)) {
        if (mShortcutProhibited) {
            mShortcutProhibited = false;
            mShortcutFailPos = osg::Vec3f();
        }
        return true;
    }
    if (mShortcutFailPos == osg::Vec3f()) {
        mShortcutProhibited = true;
        mShortcutFailPos = startPoint;
    }

    return false;
}

bool MWMechanics::AiPackage::doesPathNeedRecalc(const osg::Vec3f& newDest, const MWWorld::Ptr& actor) const {
    return mPathFinder.getPath().empty() || getPathDistance(actor, mPathFinder.getPath().back(), newDest) > 10
        || mPathFinder.getPathCell() != actor.getCell();
}

bool MWMechanics::AiPackage::isNearInactiveCell(osg::Vec3f position) {
    const MWWorld::Cell* playerCell = getPlayer().getCell()->getCell();
    if (playerCell->isExterior()) {
        // get actor's distance from origin of center cell
        ESM::makeCoordinateConverter(*playerCell).toLocal(position);

        // currently assumes 3 x 3 grid for exterior cells, with player at center cell.
        // AI shuts down actors before they reach edges of 3 x 3 grid.
        const float distanceFromEdge = 200.0;
        float minThreshold = (-1.0f * ESM::Land::REAL_SIZE) + distanceFromEdge;
        float maxThreshold = (2.0f * ESM::Land::REAL_SIZE) - distanceFromEdge;
        return (position.x() < minThreshold) || (maxThreshold < position.x()) || (position.y() < minThreshold)
            || (maxThreshold < position.y());
    }
    return false;
}

bool MWMechanics::AiPackage::isReachableRotatingOnTheRun(const MWWorld::Ptr& actor, const osg::Vec3f& dest) {
    // get actor's shortest radius for moving in circle
    float speed = actor.getClass().getMaxSpeed(actor);
    speed += speed * 0.1f; // 10% real speed inaccuracy
    float radius = speed / getAngularVelocity(speed);

    // get radius direction to the center
    const float* rot = actor.getRefData().getPosition().rot;
    osg::Quat quatRot(rot[0], -osg::X_AXIS, rot[1], -osg::Y_AXIS, rot[2], -osg::Z_AXIS);
    osg::Vec3f dir = quatRot * osg::Y_AXIS; // actor's orientation direction is a tangent to circle
    osg::Vec3f radiusDir = dir ^ osg::Z_AXIS; // radius is perpendicular to a tangent
    radiusDir.normalize();
    radiusDir *= radius;

    // pick up the nearest center candidate
    osg::Vec3f pos = actor.getRefData().getPosition().asVec3();
    osg::Vec3f center1 = pos - radiusDir;
    osg::Vec3f center2 = pos + radiusDir;
    osg::Vec3f center = (center1 - dest).length2() < (center2 - dest).length2() ? center1 : center2;

    float distToDest = (center - dest).length();

    // if pathpoint is reachable for the actor rotating on the run:
    // no points of actor's circle should be farther from the center than destination point
    return (radius <= distToDest);
}

void MWMechanics::AiPackage::lookForPath(
    const MWWorld::Ptr& actor,
    const osg::Vec3f& dest,
    const float endTolerance,
    const Nav::Reach reach
) {
    const MWBase::World* world = MWBase::Environment::get().getWorld();
    const ESM::Pathgrid* pathgrid = world->getStore().get<ESM::Pathgrid>().search(*actor.getCell()->getCell());
    const Nav::Flags navigatorFlags = getNavigatorFlags(actor);
    mPathFinder.buildLimitedPath(
        actor, actor.getRefData().getPosition().asVec3(), dest, getPathGridGraph(pathgrid),
        world->getPathfindingAgentBounds(actor), navigatorFlags, getAreaCosts(actor, navigatorFlags), endTolerance,
        reach
    );
}

Nav::Flags MWMechanics::AiPackage::getNavigatorFlags(const MWWorld::Ptr& actor) const {
    const MWWorld::Class& actorClass = actor.getClass();
    Nav::Flags result = Nav::Flag_none;

    if ((actorClass.isPureWaterCreature(actor)
            || (getTypeId() != AiPackageTypeId::Wander
                && ((Settings::game().mAllowActorsToFollowOverWaterSurface && getTypeId() == AiPackageTypeId::Follow)
                    || actorClass.canSwim(actor) || hasWaterWalking(actor))))
        && actorClass.getSwimSpeed(actor) > 0) {
        result |= Nav::Flag_swim;
    }

    if (actorClass.canWalk(actor) && actor.getClass().getWalkSpeed(actor) > 0) {
        result |= Nav::Flag_walk;
        if (getTypeId() != AiPackageTypeId::Wander) {
            result |= Nav::Flag_usePathgrid;
        }
    }

    if (canOpenDoors(actor) && getTypeId() != AiPackageTypeId::Wander) {
        result |= Nav::Flag_openDoor;
    }

    return result;
}

Nav::AreaCosts MWMechanics::AiPackage::getAreaCosts(const MWWorld::Ptr& actor, Nav::Flags flags) const {
    Nav::AreaCosts costs;
    const MWWorld::Class& actorClass = actor.getClass();

    const float walkSpeed = [&] {
        if ((flags & Nav::Flag_walk) == 0) {
            return 0.0f;
        }
        if (getTypeId() == AiPackageTypeId::Wander) {
            return actorClass.getWalkSpeed(actor);
        }
        return actorClass.getRunSpeed(actor);
    }();

    const float swimSpeed = [&] {
        if ((flags & Nav::Flag_swim) == 0) {
            return 0.0f;
        }
        if (hasWaterWalking(actor)) {
            return walkSpeed;
        }
        return actorClass.getSwimSpeed(actor);
    }();

    const float maxSpeed = std::max(swimSpeed, walkSpeed);

    if (maxSpeed == 0) {
        return costs;
    }

    const float swimFactor = swimSpeed / maxSpeed;
    const float walkFactor = walkSpeed / maxSpeed;

    costs.mWater = divOrMax(costs.mWater, swimFactor);
    costs.mDoor = divOrMax(costs.mDoor, walkFactor);
    costs.mPathgrid = divOrMax(costs.mPathgrid, walkFactor);
    costs.mGround = divOrMax(costs.mGround, walkFactor);

    return costs;
}

osg::Vec3f MWMechanics::AiPackage::getNextPathPoint(const osg::Vec3f& destination) const {
    return mPathFinder.getPath().empty() ? destination : mPathFinder.getPath().front();
}

float MWMechanics::AiPackage::getNextPathPointTolerance(
    float speed,
    float duration,
    const osg::Vec3f& halfExtents
) const {
    if (mPathFinder.getPathSize() <= 1) {
        return std::max(DEFAULT_TOLERANCE, mLastDestinationTolerance);
    }
    return getPointTolerance(speed, duration, halfExtents);
}
