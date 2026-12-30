#include "walkers.hpp"

#include <cstdint>
#include <format>
#include <iterator>
#include <ostream>
#include <string_view>

#include <osg/Quat>
#include <osg/Vec3d>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/aipackage.hpp>
#include <apps/openmw/mwmechanics/aipackagetypeid.hpp>
#include <apps/openmw/mwmechanics/aisequence.hpp>
#include <apps/openmw/mwmechanics/aisetting.hpp>
#include <apps/openmw/mwmechanics/aitravel.hpp>
#include <apps/openmw/mwmechanics/creaturestats.hpp>
#include <apps/openmw/mwphysics/collisiontype.hpp>
#include <apps/openmw/mwphysics/raycasting.hpp>
#include <apps/openmw/mwrender/camera.hpp>
#include <apps/openmw/mwrender/navigationview.hpp>
#include <apps/openmw/mwrender/renderingmanager.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/manualref.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <apps/rtxtool/model/stopdescription.hpp>
#include <components/debug/debugging.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/util.hpp>
#include <components/settings/values.hpp>

namespace RtxTool {
namespace {
/// How far the crosshair reaches, and how far down from the eye the ground is looked for.
constexpr float sReach = 20000.0f;

constexpr std::size_t sOriginCount = 7;

std::string_view nameOf(const MWMechanics::PathOrigin origin) {
    constexpr std::array<std::string_view, sOriginCount> names{ "over the mesh", "over the mesh and the pathgrid",
        "part of the way", "over the pathgrid", "straight on", "with no mesh", "not found" };
    return names[static_cast<std::size_t>(origin)];
}

MWWorld::Ptr actorOf(const ESM::RefNum number) {
    const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(number);
    return actor.isEmpty() || !actor.isInCell() || actor.getCellRef().getCount() == 0 ? MWWorld::Ptr() : actor;
}

osg::Vec3f placeOf(const MWWorld::Ptr& actor) {
    return actor.getRefData().getPosition().asVec3();
}

/// The path `actor` walks, or null where it walks none.
const MWMechanics::PathFinder* pathOf(const MWWorld::Ptr& actor) {
    const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
    if (stats.isDead() || stats.getAiSequence().isEmpty()) {
        return nullptr;
    }
    const MWMechanics::PathFinder& path = stats.getAiSequence().getActivePackage().getPathFinder();
    return path.getAnswer().has_value() ? &path : nullptr;
}

float lengthOf(const osg::Vec3f& from, const MWMechanics::PathFinder& path) {
    float length = 0.0f;
    osg::Vec3f last = from;
    for (const osg::Vec3f& point : path.getPath()) {
        length += (point - last).length();
        last = point;
    }
    return length;
}
} // namespace

std::optional<Walkers::Aimed> Walkers::aim() {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const MWRender::Camera& camera = *world.getRenderingManager()->getCamera();
    const osg::Vec3f eye(camera.getPosition());
    const osg::Vec3f ahead(camera.getOrient() * osg::Vec3d(0.0, sReach, 0.0));

    constexpr std::int32_t mask = MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
        | MWPhysics::CollisionType_Door | MWPhysics::CollisionType_Actor;
    const MWPhysics::RayCastingResult met
        = world.getRayCasting()->castRay(eye, eye + ahead, { world.getPlayerPtr() }, {}, mask);
    if (!met.mHit) {
        return std::nullopt;
    }
    if (!met.mHitObject.isEmpty() && met.mHitObject.getClass().isActor()) {
        return Aimed{ .mPlace = placeOf(met.mHitObject), .mActor = met.mHitObject };
    }
    return Aimed{ .mPlace = met.mHitPos, .mActor = {} };
}

MWWorld::Ptr Walkers::stand(const WalkerSize size, const osg::Vec3f& place) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    std::optional<Walker>& walker = mWalkers[static_cast<std::size_t>(size)];
    if (walker.has_value()) {
        if (const MWWorld::Ptr before = actorOf(walker->mNumber); !before.isEmpty()) {
            world.deleteObject(before);
        }
        walker.reset();
    }

    const ESM::RefId who = mChoice.choose(size, place);
    if (who.empty()) {
        Log(Debug::Warning) << "No walker is the " << RtxTool::nameOf(size) << ": the content has none";
        return {};
    }

    MWWorld::CellStore* cell = world.getPlayerPtr().getCell();
    if (cell->isExterior()) {
        cell = &MWBase::Environment::get().getWorldModel()->getExterior(
            ESM::positionToExteriorCellLocation(place.x(), place.y(), cell->getCell()->getWorldSpace())
        );
    }

    ESM::Position position{};
    position.pos[0] = place.x();
    position.pos[1] = place.y();
    position.pos[2] = place.z();
    MWWorld::ManualRef reference(*MWBase::Environment::get().getESMStore(), who);
    reference.getPtr().getCellRef().setPosition(position);
    const MWWorld::Ptr placed = world.placeObject(reference.getPtr(), cell, position);
    placed.getClass().adjustPosition(placed, true);

    // Of one mind: it goes where it is sent, and nothing it meets turns it aside.
    MWMechanics::CreatureStats& stats = placed.getClass().getCreatureStats(placed);
    stats.getAiSequence().clear();
    for (const MWMechanics::AiSetting setting : { MWMechanics::AiSetting::Hello, MWMechanics::AiSetting::Fight,
             MWMechanics::AiSetting::Flee, MWMechanics::AiSetting::Alarm }) {
        stats.setAiSetting(setting, 0);
    }

    walker = Walker{ .mNumber = placed.getCellRef().getRefNum() };
    return placed;
}

void Walkers::send(const WalkerSize size, const osg::Vec3f& goal, const Place& standing) {
    std::optional<Walker>& walker = mWalkers[static_cast<std::size_t>(size)];
    MWWorld::Ptr actor = walker.has_value() ? actorOf(walker->mNumber) : MWWorld::Ptr();
    if (actor.isEmpty()) {
        // One not stood anywhere sets out from under the eye.
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const osg::Vec3f eye(world.getRenderingManager()->getCamera()->getPosition());
        const MWPhysics::RayCastingResult ground = world.getRayCasting()->castRay(
            eye, eye - osg::Vec3f(0.0f, 0.0f, sReach),
            MWPhysics::CollisionType_World | MWPhysics::CollisionType_HeightMap
        );
        if (!ground.mHit) {
            Log(Debug::Warning) << "No walker sets out: there is no ground under the eye";
            return;
        }
        actor = stand(size, ground.mHitPos);
        if (actor.isEmpty()) {
            return;
        }
    }

    MWMechanics::AiSequence& packages = actor.getClass().getCreatureStats(actor).getAiSequence();
    packages.clear();
    packages.stack(MWMechanics::AiTravel(goal.x(), goal.y(), goal.z(), false), actor);

    const osg::Vec3f from = placeOf(actor);
    walker->mGoing = Going{
        .mWalk = Walk{ .mCell = standing.mStand.mCell,
            .mWalker = size == WalkerSize::LargestHere ? actor.getCellRef().getRefId().toString()
                                                       : std::string(RtxTool::nameOf(size)),
            .mFrom = from,
            .mTo = goal },
        .mWatch = WalkWatch(from),
    };
    MWBase::Environment::get().getWorld()->getRenderingManager()->getNavigationView().mChosen = walker->mNumber;
}

void Walkers::take(const NavigationPress& press, const Place& standing) {
    MWRender::NavigationView& view = MWBase::Environment::get().getWorld()->getRenderingManager()->getNavigationView();
    view.mMesh = view.mMesh != press.mMesh;
    view.mEveryPath = view.mEveryPath != press.mEveryPath;

    if (press.mTakeAway) {
        for (std::optional<Walker>& walker : mWalkers) {
            if (walker.has_value()) {
                if (const MWWorld::Ptr actor = actorOf(walker->mNumber); !actor.isEmpty()) {
                    MWBase::Environment::get().getWorld()->deleteObject(actor);
                }
                walker.reset();
            }
        }
    }

    if (press.mWalker.has_value()) {
        const std::optional<Aimed> aimed = aim();
        if (!aimed.has_value()) {
            Log(Debug::Warning) << "The crosshair is on nothing a walker could stand on";
            return;
        }
        if (!press.mStand) {
            send(*press.mWalker, aimed->mPlace, standing);
        } else if (const MWWorld::Ptr placed = stand(*press.mWalker, aimed->mPlace); !placed.isEmpty()) {
            view.mChosen = placed.getCellRef().getRefNum();
        }
    }
}

void Walkers::follow(Walker& walker, const MWWorld::Ptr& actor, const float seconds, const Place& standing) {
    Going& going = *walker.mGoing;
    const MWMechanics::AiSequence& packages = actor.getClass().getCreatureStats(actor).getAiSequence();
    if (const MWMechanics::PathFinder* const path = pathOf(actor); path != nullptr) {
        going.mOrigin = path->getAnswer()->mOrigin;
    }

    const WalkEnd end
        = going.mWatch.step(placeOf(actor), packages.hasPackage(MWMechanics::AiPackageTypeId::Travel), seconds);
    if (end == WalkEnd::Walking) {
        return;
    }

    Debug::getRawStdout() << describeWalk(
        going.mWalk, std::format("{}-{}", describeId(standing), going.mWalk.mWalker),
        std::format(
            "{} after {:.1f} s, {}", end == WalkEnd::Arrived ? "arrived" : "stuck", going.mWatch.getSeconds(),
            going.mOrigin.has_value() ? nameOf(*going.mOrigin) : "with no path asked for"
        )
    ) << std::flush;
    walker.mGoing.reset();
}

void Walkers::step(const Place& standing) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const double now = world.getTimeManager()->getSimulationTime();
    const auto seconds = static_cast<float>(now - mStepped.value_or(now));
    mStepped = now;

    MWRender::NavigationView& view = world.getRenderingManager()->getNavigationView();
    view.mWalkers.clear();
    view.mPlanned.clear();

    const std::optional<Aimed> aimed = view.mMesh || view.mEveryPath ? aim() : std::nullopt;
    if (aimed.has_value() && !aimed->mActor.isEmpty()) {
        view.mChosen = aimed->mActor.getCellRef().getRefNum();
    }

    for (std::optional<Walker>& walker : mWalkers) {
        if (!walker.has_value()) {
            continue;
        }
        const MWWorld::Ptr actor = actorOf(walker->mNumber);
        if (actor.isEmpty()) {
            walker.reset();
            continue;
        }

        view.mWalkers.push_back(walker->mNumber);
        if (walker->mGoing.has_value()) {
            follow(*walker, actor, seconds, standing);
        } else if (view.mMesh && aimed.has_value() && aimed->mActor != actor) {
            const osg::Vec3f goal = aimed->mPlace;
            MWMechanics::AiTravel plan(goal.x(), goal.y(), goal.z(), false);
            plan.lookForPath(actor, goal);
            view.mPlanned.push_back(MWRender::PlannedPath{ .mFrom = placeOf(actor), .mPath = plan.getPathFinder() });
        }
    }
}

void Walkers::describe(std::string& title) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const MWRender::NavigationView& view = world.getRenderingManager()->getNavigationView();
    if (!view.mMesh && !view.mEveryPath) {
        return;
    }

    const MWWorld::Ptr chosen = view.mChosen.has_value() ? actorOf(*view.mChosen) : MWWorld::Ptr();
    if (!chosen.isEmpty()) {
        const osg::Vec3f half = world.getHalfExtents(chosen);
        std::format_to(
            std::back_inserter(title), " - {} {:.0f}×{:.0f}×{:.0f}", chosen.getCellRef().getRefId().toString(),
            2.0f * half.x(), 2.0f * half.y(), 2.0f * half.z()
        );
        const osg::Vec3f from = placeOf(chosen);
        const MWMechanics::PathFinder* path = pathOf(chosen);
        if (path == nullptr || path->getAnswer()->mArrived) {
            path = nullptr;
            for (const MWRender::PlannedPath& planned : view.mPlanned) {
                if (planned.mFrom == from) {
                    path = &planned.mPath;
                }
            }
        }
        if (path != nullptr && path->getAnswer().has_value()) {
            std::format_to(
                std::back_inserter(title), ", {}, {:.0f} units", nameOf(path->getAnswer()->mOrigin),
                lengthOf(from, *path)
            );
        }
    }

    if (view.mEveryPath) {
        std::array<std::uint32_t, sOriginCount> counts{};
        mActors.clear();
        MWBase::Environment::get().getMechanicsManager()->getActorsInRange(
            placeOf(world.getPlayerPtr()), static_cast<float>(Settings::game().mActorsProcessingRange), mActors
        );
        for (const MWWorld::Ptr& actor : mActors) {
            if (const MWMechanics::PathFinder* const path = pathOf(actor);
                path != nullptr && !path->getAnswer()->mArrived) {
                ++counts[static_cast<std::size_t>(path->getAnswer()->mOrigin)];
            }
        }
        for (std::size_t i = 0; i < counts.size(); ++i) {
            if (counts[i] != 0) {
                std::format_to(
                    std::back_inserter(title), " - {} {}", counts[i], nameOf(static_cast<MWMechanics::PathOrigin>(i))
                );
            }
        }
    }
}
} // namespace RtxTool
