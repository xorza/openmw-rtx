#include "walkers.hpp"

#include <cstdint>
#include <format>
#include <iterator>
#include <ostream>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <osg/Quat>
#include <osg/Vec3d>
#include <osg/Vec3f>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/aisequence.hpp>
#include <apps/openmw/mwmechanics/aitravel.hpp>
#include <apps/openmw/mwphysics/collisiontype.hpp>
#include <apps/openmw/mwphysics/raycasting.hpp>
#include <apps/openmw/mwrender/camera.hpp>
#include <apps/openmw/mwrender/navigationview.hpp>
#include <apps/openmw/mwrender/renderingmanager.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <apps/rtxtool/model/stopdescription.hpp>
#include <components/convert/convert.hpp>
#include <components/debug/debuglog.hpp>
#include <components/settings/values.hpp>
#include <components/startup/logging.hpp>

namespace RtxTool {
namespace {
/// How far the crosshair reaches, and how far down from the eye the ground is looked for.
constexpr float sReach = 20000.0f;

constexpr std::size_t sOriginCount = 7;

float lengthOf(const glm::vec3& from, const MWMechanics::PathFinder& path) {
    float length = 0.0f;
    glm::vec3 last = from;
    for (const osg::Vec3f& reached : path.getPath()) {
        const glm::vec3 point = Convert::toGlm(reached);
        length += glm::length(point - last);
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
    return Aimed{ .mPlace = Convert::toGlm(met.mHitPos), .mActor = {} };
}

void Walkers::stand(const WalkerSize size, const glm::vec3& place) {
    std::optional<Walker>& walker = mWalkers[static_cast<std::size_t>(size)];
    if (walker.has_value()) {
        walker->remove();
        walker.reset();
    }

    const std::optional<WalkerChoice::Chosen> who
        = size == WalkerSize::LargestHere ? mChoice.chooseLargestAbout(place) : mChoice.choose(size);
    if (!who.has_value()) {
        Log(Debug::Warning) << "No walker is the " << nameOf(size) << ": the content has none";
        return;
    }
    walker.emplace(who->mId, place);
}

void Walkers::send(const WalkerSize size, const glm::vec3& goal, const Place& standing) {
    std::optional<Walker>& walker = mWalkers[static_cast<std::size_t>(size)];
    if (!walker.has_value() || walker->get().isEmpty()) {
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
        stand(size, Convert::toGlm(ground.mHitPos));
        if (!walker.has_value()) {
            return;
        }
    }

    // By its id where it is the largest of this place alone.
    std::string who = size == WalkerSize::LargestHere ? walker->get().getCellRef().getRefId().toString()
                                                      : std::string(nameOf(size));
    std::string name = std::format("{}-{}", describeId(standing), who);
    walker->send(
        Walk{ .mName = std::move(name),
            .mCell = standing.mStand.mCell,
            .mWalker = std::move(who),
            .mFrom = placeOf(walker->get()),
            .mTo = goal }
    );
    MWBase::Environment::get().getWorld()->getRenderingManager()->getNavigationView().mChosen = walker->getNumber();
}

void Walkers::take(const NavigationPress& press, const Place& standing) {
    MWRender::NavigationView& view = MWBase::Environment::get().getWorld()->getRenderingManager()->getNavigationView();
    view.mMesh = view.mMesh != press.mMesh;
    view.mEveryPath = view.mEveryPath != press.mEveryPath;

    if (press.mTakeAway) {
        for (std::optional<Walker>& walker : mWalkers) {
            if (walker.has_value()) {
                walker->remove();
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
        } else {
            stand(*press.mWalker, aimed->mPlace);
            if (const std::optional<Walker>& walker = mWalkers[static_cast<std::size_t>(*press.mWalker)];
                walker.has_value()) {
                view.mChosen = walker->getNumber();
            }
        }
    }
}

void Walkers::step() {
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
        const MWWorld::Ptr actor = walker->get();
        if (actor.isEmpty()) {
            walker.reset();
            continue;
        }

        view.mWalkers.push_back(walker->getNumber());
        if (walker->isWalking()) {
            if (const std::optional<Walker::Ended> ended = walker->step(seconds); ended.has_value()) {
                Startup::getRawStdout() << describeWalk(ended->mWalk, describeEnd(*ended)) << std::flush;
            }
        } else if (view.mMesh && aimed.has_value() && aimed->mActor != actor) {
            const glm::vec3 goal = aimed->mPlace;
            MWMechanics::AiTravel plan(goal.x, goal.y, goal.z, false);
            plan.lookForPath(actor, Convert::toOsg(goal));
            view.mPlanned.push_back(
                MWRender::PlannedPath{ .mFrom = Convert::toOsg(placeOf(actor)), .mPath = plan.getPathFinder() }
            );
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
        const glm::vec3 half = Convert::toGlm(world.getHalfExtents(chosen));
        std::format_to(
            std::back_inserter(title), " - {} {:.0f}×{:.0f}×{:.0f}", chosen.getCellRef().getRefId().toString(),
            2.0f * half.x, 2.0f * half.y, 2.0f * half.z
        );
        const glm::vec3 from = placeOf(chosen);
        const MWMechanics::PathFinder* path = pathOf(chosen);
        if (path == nullptr || path->getAnswer()->mArrived) {
            path = nullptr;
            for (const MWRender::PlannedPath& planned : view.mPlanned) {
                if (planned.mFrom == Convert::toOsg(from)) {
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
            Convert::toOsg(placeOf(world.getPlayerPtr())), static_cast<float>(Settings::game().mActorsProcessingRange),
            mActors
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
