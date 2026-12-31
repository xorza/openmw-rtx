#include "walker.hpp"

#include <array>
#include <cstddef>
#include <format>
#include <utility>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/aipackage.hpp>
#include <apps/openmw/mwmechanics/aipackagetypeid.hpp>
#include <apps/openmw/mwmechanics/aisequence.hpp>
#include <apps/openmw/mwmechanics/aisetting.hpp>
#include <apps/openmw/mwmechanics/aitravel.hpp>
#include <apps/openmw/mwmechanics/creaturestats.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/manualref.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <components/convert/convert.hpp>
#include <components/esm/position.hpp>
#include <components/esm/util.hpp>

namespace RtxTool {
namespace {
/// How near `AiTravel` lets its walker stop, beside half its height.
constexpr float sTravelEnds = 64.0f;

Travel travelOf(const MWWorld::Ptr& actor, const std::optional<MWMechanics::PathOrigin> origin) {
    if (!actor.getClass().getCreatureStats(actor).getAiSequence().hasPackage(MWMechanics::AiPackageTypeId::Travel)) {
        return Travel::Over;
    }
    return origin == MWMechanics::PathOrigin::Pathgrid || origin == MWMechanics::PathOrigin::NotFound
        ? Travel::WithoutAWay
        : Travel::OnAWay;
}
} // namespace

std::string_view nameOf(const MWMechanics::PathOrigin origin) {
    constexpr std::array<std::string_view, 7> names{ "over the mesh", "over the mesh and the pathgrid",
        "part of the way", "over the pathgrid", "straight on", "with no mesh", "not found" };
    return names[static_cast<std::size_t>(origin)];
}

MWWorld::Ptr actorOf(const ESM::RefNum number) {
    const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(number);
    return actor.isEmpty() || !actor.isInCell() || actor.getCellRef().getCount() == 0 ? MWWorld::Ptr() : actor;
}

glm::vec3 placeOf(const MWWorld::Ptr& actor) {
    return Convert::toGlm(actor.getRefData().getPosition().asVec3());
}

const MWMechanics::PathFinder* pathOf(const MWWorld::Ptr& actor) {
    const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
    if (stats.isDead() || stats.getAiSequence().isEmpty()) {
        return nullptr;
    }
    const MWMechanics::PathFinder& path = stats.getAiSequence().getActivePackage().getPathFinder();
    return path.getAnswer().has_value() ? &path : nullptr;
}

Walker::Walker(const ESM::RefId& who, const glm::vec3& place) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    MWWorld::CellStore* cell = world.getPlayerPtr().getCell();
    if (cell->isExterior()) {
        cell = &MWBase::Environment::get().getWorldModel()->getExterior(
            ESM::positionToExteriorCellLocation(place.x, place.y, cell->getCell()->getWorldSpace())
        );
    }

    ESM::Position position{};
    position.pos[0] = place.x;
    position.pos[1] = place.y;
    position.pos[2] = place.z;
    MWWorld::ManualRef reference(*MWBase::Environment::get().getESMStore(), who);
    reference.getPtr().getCellRef().setPosition(position);
    const MWWorld::Ptr placed = world.placeObject(reference.getPtr(), cell, position);
    placed.getClass().adjustPosition(placed, true);

    MWMechanics::CreatureStats& stats = placed.getClass().getCreatureStats(placed);
    stats.getAiSequence().clear();
    for (const MWMechanics::AiSetting setting : { MWMechanics::AiSetting::Hello, MWMechanics::AiSetting::Fight,
             MWMechanics::AiSetting::Flee, MWMechanics::AiSetting::Alarm }) {
        stats.setAiSetting(setting, 0);
    }
    mNumber = placed.getCellRef().getRefNum();
}

void Walker::send(Walk walk) {
    const MWWorld::Ptr actor = get();
    MWMechanics::AiSequence& packages = actor.getClass().getCreatureStats(actor).getAiSequence();
    packages.clear();
    packages.stack(MWMechanics::AiTravel(walk.mTo.x, walk.mTo.y, walk.mTo.z, false), actor);

    walk.mFrom = placeOf(actor);
    const float reach = sTravelEnds + MWBase::Environment::get().getWorld()->getHalfExtents(actor).z();
    const WalkWatch watch(walk.mFrom, walk.mTo, reach);
    mGoing = Going{ .mWalk = std::move(walk), .mWatch = watch };
}

std::optional<Walker::Ended> Walker::step(const float seconds) {
    if (!mGoing.has_value()) {
        return std::nullopt;
    }

    const MWWorld::Ptr actor = get();
    if (const MWMechanics::PathFinder* const path = pathOf(actor); path != nullptr) {
        mGoing->mOrigin = path->getAnswer()->mOrigin;
    }
    const WalkEnd end = mGoing->mWatch.step(placeOf(actor), travelOf(actor, mGoing->mOrigin), seconds);
    if (end == WalkEnd::Walking) {
        return std::nullopt;
    }

    Ended ended{ .mWalk = std::move(mGoing->mWalk),
        .mEnd = end,
        .mSeconds = mGoing->mWatch.getSeconds(),
        .mOrigin = mGoing->mOrigin };
    mGoing.reset();
    return ended;
}

std::string describeEnd(const Walker::Ended& ended) {
    return std::format(
        "{} after {:.1f} s, {}", nameOf(ended.mEnd), ended.mSeconds,
        ended.mOrigin.has_value() ? nameOf(*ended.mOrigin) : "with no path asked for"
    );
}

void Walker::remove() {
    if (const MWWorld::Ptr actor = get(); !actor.isEmpty()) {
        MWBase::Environment::get().getWorld()->deleteObject(actor);
    }
    mGoing.reset();
}
} // namespace RtxTool
