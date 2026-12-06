#include "cellplacer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include <osg/Matrixd>
#include <osg/Matrixf>
#include <osg/Vec3d>

#include <components/misc/result.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/common/finite.hpp>
#include <components/rtx/common/rowspan.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/mirror/billboardfacing.hpp>
#include <components/rtx/mirror/lightbuilder.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/placementkey.hpp>
#include <components/rtx/scene/placementtable.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/worldtransform.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/terrain/pagedcellref.hpp>

#include "cellgrid.hpp"
#include "held.hpp"
#include "prepared.hpp"

namespace Rtx
{
    namespace
    {
        /// A reference's name where nothing else names it, in room of its own: a refusal the scene already holds is
        /// named again on every move of its reference, and allocates nothing.
        class RefNumName
        {
        public:
            explicit RefNumName(const ESM::RefNum refnum)
            {
                const auto written = std::format_to_n(mText.data(), static_cast<std::ptrdiff_t>(mText.size()),
                    "reference {:#x} of content file {}", refnum.mIndex, refnum.mContentFile);
                mLength = static_cast<std::size_t>(written.out - mText.data());
            }

            std::string_view get() const { return std::string_view(mText.data(), mLength); }

        private:
            std::array<char, 64> mText{};
            std::size_t mLength = 0;
        };
    }

    void CellPlacer::setReferenceEnabled(const ESM::RefNum refnum, const bool enabled)
    {
        mWord.setEnabled(refnum, enabled);
        changeReference(refnum, [&](ReferenceState& state) { state.mDisabled = !enabled; });
    }

    void CellPlacer::blacklistReference(const ESM::RefNum refnum)
    {
        if (mWord.blacklist(refnum))
            changeReference(refnum, [](ReferenceState& state) { state.mBlacklisted = true; });
    }

    void CellPlacer::moveReference(const ESM::RefNum refnum, const ReferencePlace& place, const ReferenceStands stands)
    {
        // **A place that is not finite stands the reference nowhere**, as both readers refuse a content's
        // (`finiteTransformOf`, `SceneExtractor`): a NaN in the top level is a structure the trace walks to no answer,
        // and a lamp there is one no light is made of.
        osg::Matrixf transform = transformOf(place);
        const bool finite = isFinite(transform);
        if (!finite)
        {
            mScene.refusals().refuse(Refused::Model, RefNumName(refnum).get(),
                "the game moved it to a position, a rotation or a scale that is not a number");
            transform = osg::Matrixf();
        }
        const bool away = stands == ReferenceStands::Away || !finite;
        const ReferenceWord::MovedEntry entry = mWord.move(refnum, transform, away);
        ReferenceWord::Moved& moved = entry.mMoved;

        // **The one cell that holds it, once found**: a script swings a lantern on every frame its
        // cell is loaded, and a search of every cell held for each swing was a search of hundreds.
        if (moved.mHome.has_value())
        {
            if (HeldCell* const home = mCells.find(*moved.mHome))
                standAt(*home, refnum, &moved.mTransform, away);
            return;
        }

        // **And no cell, once searched**: a reference no held cell holds — an actor the scene
        // graph mirrors, which the physics moves on every frame — was searched for in every cell
        // held on each move. A cell held after the search looks for it as it is held (`adoptPlacements`).
        if (entry.mKnown)
            return;
        for (HeldCell& held : mCells)
            if (standAt(held, refnum, &moved.mTransform, away))
                moved.mHome = held.mCell;
    }

    void CellPlacer::setGate(const std::uint32_t gate, const Terrain::GateState state)
    {
        mWord.setGate(gate, state);

        for (HeldCell& cell : mCells)
        {
            const auto [first, last] = std::ranges::equal_range(cell.mByGate, gate, std::less<>{}, &GateSpot::mGate);
            for (const GateSpot& spot : std::ranges::subrange(first, last))
                if (spot.mAt < cell.mPlacements.size())
                    restand(cell.mPlacements[spot.mAt], spot.mAt < cell.mShown, mPlaced);
            // Nothing to restand of a lamp: `place` builds every lamp's light again on every walk, and reads the gate
            // then.
        }
    }

    void CellPlacer::setNightDay(const NightDayMode mode)
    {
        if (!mWord.setNightDay(mode))
            return;

        // One frame restands every switched placement held, as the game turns every switch of its
        // own cells on that frame.
        forEachPlacementWhere([](const Placement& placement) { return !placement.mModes.isEvery(); },
            [&](Placement& placement, bool shown) { restand(placement, shown, mPlaced); });
        for (HeldGrass& grass : mGrass)
            for (Placement& placement : grass.mPlacements)
                if (!placement.mModes.isEvery())
                    restand(placement, grass.mShown, mGrassPlaced);
    }

    template <class Match, class Visit>
    void CellPlacer::forEachPlacementWhere(Match match, Visit visit)
    {
        // Every cell, because none is indexed by what is asked: a gate and the day-night mode each
        // move rarely enough that the walk is cheaper than an index kept for it. A reference is
        // indexed, because the game blacklists one for every object a script moves.
        for (HeldCell& cell : mCells)
            for (std::size_t slot = 0; slot < cell.mPlacements.size(); ++slot)
                if (match(cell.mPlacements[slot]))
                    visit(cell.mPlacements[slot], slot < cell.mShown);
    }

    template <class Match, class Change>
    void CellPlacer::changeReferencesWhere(Match match, Change change)
    {
        forEachPlacementWhere([&](const Placement& placement) { return match(placement.mState); },
            [&](Placement& placement, bool shown) {
                change(placement.mState);
                restand(placement, shown, mPlaced);
            });

        // Nothing to restand: `place` builds every lamp's light again on every walk, and reads
        // the state then.
        for (HeldCell& cell : mCells)
            for (HeldLight& lamp : cell.mLights)
                if (match(lamp.mState))
                    change(lamp.mState);
    }

    template <class Change>
    void CellPlacer::changeReference(const ESM::RefNum refnum, Change change)
    {
        for (HeldCell& cell : mCells)
        {
            const auto [first, last]
                = std::ranges::equal_range(cell.mByReference, refnum, std::less<>{}, &ReferenceSpot::mRefNum);
            for (const ReferenceSpot& spot : std::ranges::subrange(first, last))
            {
                if (spot.mAt >= cell.mPlacements.size())
                {
                    change(cell.mLights[spot.mAt - cell.mPlacements.size()].mState);
                    continue;
                }

                Placement& placement = cell.mPlacements[spot.mAt];
                change(placement.mState);
                restand(placement, spot.mAt < cell.mShown, mPlaced);
            }
        }
    }

    void CellPlacer::forgetReferences()
    {
        for (const ReferenceWord::Moved& moved : mWord.getMoved())
            if (moved.mHome.has_value())
                if (HeldCell* const home = mCells.find(*moved.mHome))
                    standAt(*home, moved.mRefNum, nullptr, false);
        mWord.forget();

        changeReferencesWhere([](const ReferenceState& state) { return state.mDisabled || state.mBlacklisted; },
            [](ReferenceState& state) {
                state.mDisabled = false;
                state.mBlacklisted = false;
            });
    }

    void CellPlacer::restand(Placement& placement, const bool shown, std::uint32_t& standing)
    {
        if (!shown)
            return;

        const bool wanted = mWord.stands(placement);
        if (wanted && !placement.mStood.isStanding())
            stand(placement.mStood, standing);
        else if (!wanted)
            drop(placement.mStood, standing);
    }

    void CellPlacer::collectStanding(std::vector<ESM::RefNum>& into) const
    {
        for (const HeldCell& cell : mCells)
            for (std::size_t at = 0; at < cell.mShown; ++at)
                if (cell.mPlacements[at].mStood.isStanding())
                    into.push_back(cell.mPlacements[at].mState.mRefNum);
    }

    void CellPlacer::collectGateVerdicts(const osg::Vec4i& activeGrid, std::vector<GateVerdict>& into) const
    {
        for (const HeldCell& cell : mCells)
            if (inActiveGrid(cell.mCell, activeGrid))
                collectGateVerdicts(cell, into);
    }

    void CellPlacer::collectGateVerdicts(const HeldCell& cell, std::vector<GateVerdict>& into) const
    {
        const std::size_t first = into.size();
        const auto verdictOn = [&](const ReferenceState& reference) {
            if (reference.mGate == Terrain::sNoGate)
                return;

            const Terrain::GateState state = mWord.stateOf(reference.mGate);
            if (state == Terrain::GateState::Open || state == Terrain::GateState::Closed)
                into.push_back(
                    GateVerdict{ .mRefNum = reference.mRefNum, .mStands = state == Terrain::GateState::Open });
        };
        for (const Placement& placement : cell.mPlacements)
            verdictOn(placement.mState);
        for (const HeldLight& lamp : cell.mLights)
            verdictOn(lamp.mState);

        // A model of several parts is several placements of one reference, and a lamp is its
        // placements and its light, next to each other only by chance once the size rule's sort
        // has run.
        const auto begin = into.begin() + static_cast<std::ptrdiff_t>(first);
        std::sort(begin, into.end(),
            [](const GateVerdict& left, const GateVerdict& right) { return left.mRefNum < right.mRefNum; });
        into.erase(std::unique(begin, into.end(),
                       [](const GateVerdict& left, const GateVerdict& right) { return left.mRefNum == right.mRefNum; }),
            into.end());
    }

    void CellPlacer::holdCell(
        const PreparedCell& cell, const WorldAround& around, ExtractionStats& stats, CellHolds& holds)
    {
        // A spare comes back through `reuse`, so what it holds is room and nothing else. Held once it is whole, so
        // nothing that walks the cells as it is filled meets it.
        HeldCell& held = mCells.spare();
        held.mCell = cell.mCell;

        mGrounds.adopt(cell.mGround, held.mCell, held.mGround, around, stats);
        held.mModels.assign(cell.mModels.begin(), cell.mModels.end());
        adoptPlacements(cell, held, holds);
        mAsks.gather(held);
        mCells.hold(held);
    }

    void CellPlacer::appendPlacements(const PreparedModel& model, const CellHolds::HeldModel& adopted,
        const PreparedRef& ref, const std::uint32_t reference, const ReferenceState& state,
        std::vector<Placement>& into, std::vector<TurnedPlacement>& turned) const
    {
        for (std::size_t at = 0; at < adopted.mParts.size(); ++at)
        {
            // **A part whose mesh the walk refused stands nowhere** (`MeshResolver::adopt`): it has no row to place,
            // and its hold goes back with its model's (`CellHolds::releaseParts`). Its key is its part's index, so
            // the parts after it keep theirs.
            if (adopted.mParts[at].mMesh == sNoRow)
                continue;

            const PreparedPart& part = model.mParts[at];
            const Placement placement{
                .mStood = {
                    .mMesh = adopted.mParts[at].mMesh,
                    .mMaterial = adopted.mParts[at].mMaterial,
                    .mTransform = standingOf(model, part, ref.mTransform),
                    .mLampBody = ref.mLampBody,
                    .mClockwise = part.mClockwise,
                    .mKey = placementKeyOf(PlacementKeyKind::Referenced,
                        { ref.mRefNum.mIndex, std::bit_cast<std::uint32_t>(ref.mRefNum.mContentFile),
                            static_cast<std::uint32_t>(at) }),
                },
                .mRadius = ref.mRadius,
                .mModes = part.mModes,
                .mModel = &model,
                .mPart = &part,
                .mReference = reference,
                .mState = state,
            };
            if (part.mTurns.has_value())
                turned.push_back(
                    TurnedPlacement{ .mAt = static_cast<std::uint32_t>(into.size()), .mReference = ref.mTransform });
            into.push_back(placement);
        }
    }

    WorldTransform CellPlacer::standingOf(
        const PreparedModel& model, const PreparedPart& part, const osg::Matrixf& reference) const
    {
        // In doubles, as the frame's walk composes a node's place: a part's offset in its model is not rounded
        // against where a far land stands its reference.
        if (!part.mTurns.has_value())
            return WorldTransform(osg::Matrixd(part.mLocal) * osg::Matrixd(reference));

        // Outermost first, each billboard turned in the frame the ones above it left, as the frame's walk turns a
        // path's.
        osg::Matrixd standing(reference);
        for (const PreparedTurn& turn : model.turnsOf(*part.mTurns))
        {
            standing = osg::Matrixd(turn.mAbove) * standing;
            standing = facingEye(*turn.mBillboard, standing, mEye) * standing;
        }
        return WorldTransform(osg::Matrixd(part.mTurns->mBelow) * standing);
    }

    void CellPlacer::turn(const std::span<Placement> placements, const std::span<const TurnedPlacement> turned)
    {
        for (const TurnedPlacement& one : turned)
        {
            Placement& placement = placements[one.mAt];
            placement.mStood.mTransform = standingOf(*placement.mModel, *placement.mPart, one.mReference);
            if (placement.mStood.isStanding())
                mScene.placements().move(placement.mStood.mSlot, placement.mStood.mTransform, Stander::Ring);
        }
    }

    void CellPlacer::retierGround(const osg::Vec2i& cell, const HoldTier tier)
    {
        HeldCell* const held = mCells.find(cell);
        assert(held != nullptr && "a ground retiered whose cell is not held");
        mGrounds.retier(held->mGround, tier);
    }

    HoldTier CellPlacer::getGroundTier(const osg::Vec2i& cell) const
    {
        const HeldCell* const held = mCells.find(cell);
        return held == nullptr || !held->mGround.mStands ? HoldTier::Unheld : held->mGround.mMeshHold.getTier();
    }

    void CellPlacer::adoptPlacements(const PreparedCell& cell, HeldCell& held, CellHolds& holds)
    {
        held.mPlacements.clear();
        held.mTurned.clear();
        held.mPlaces.clear();
        held.mShown = 0;

        for (const PreparedRef& ref : cell.mRefs)
        {
            const PreparedModel& model = *cell.mModels[ref.mModel];
            appendPlacements(model, holds.knownOf(model), ref, static_cast<std::uint32_t>(held.mPlaces.size()),
                mWord.heard(ref.mRefNum, ref.mGate), held.mPlacements, held.mTurned);
            held.mPlaces.push_back(ref.mTransform);
        }

        // Largest first, as the reader sorted the references, so the size rule's answer is a prefix on every walk.
        assert(std::ranges::is_sorted(held.mPlacements, std::ranges::greater{}, &Placement::mRadius)
            && "a cell's references read out of the size rule's order");
        assert(std::ranges::is_sorted(held.mTurned, std::ranges::less{}, &TurnedPlacement::mAt)
            && "a cell's turned placements out of their slots' order, which `standAt` searches");

        held.mLights.clear();
        for (const PreparedLight& lamp : cell.mLights)
            held.mLights.push_back(HeldLight{
                .mPosition = Misc::WorldPosition(osg::Vec3d(lamp.mAnchor) * osg::Matrixd(lamp.mTransform)),
                .mAnchor = lamp.mAnchor,
                .mContent = lamp.mTransform,
                .mRecord = lamp.mRecord,
                .mState = mWord.heard(lamp.mRefNum, lamp.mGate),
                .mBodiless = lamp.mBodiless,
            });

        // By where each is met within a reference, so a change reaches a reference's placements in
        // slot order and then its lamps, as a walk of the rows would.
        held.mByReference.clear();
        held.mByReference.reserve(held.mPlacements.size() + held.mLights.size());
        for (std::size_t at = 0; at < held.mPlacements.size(); ++at)
            held.mByReference.push_back(ReferenceSpot{
                .mRefNum = held.mPlacements[at].mState.mRefNum,
                .mAt = static_cast<std::uint32_t>(at),
            });
        for (std::size_t at = 0; at < held.mLights.size(); ++at)
            held.mByReference.push_back(ReferenceSpot{
                .mRefNum = held.mLights[at].mState.mRefNum,
                .mAt = static_cast<std::uint32_t>(held.mPlacements.size() + at),
            });
        std::ranges::sort(held.mByReference, [](const ReferenceSpot& left, const ReferenceSpot& right) {
            return left.mRefNum < right.mRefNum || (left.mRefNum == right.mRefNum && left.mAt < right.mAt);
        });

        held.mByGate.clear();
        for (std::size_t at = 0; at < held.mPlacements.size(); ++at)
            if (const std::uint32_t gate = held.mPlacements[at].mState.mGate; gate != Terrain::sNoGate)
                held.mByGate.push_back(GateSpot{ .mGate = gate, .mAt = static_cast<std::uint32_t>(at) });
        for (std::size_t at = 0; at < held.mLights.size(); ++at)
            if (const std::uint32_t gate = held.mLights[at].mState.mGate; gate != Terrain::sNoGate)
                held.mByGate.push_back(
                    GateSpot{ .mGate = gate, .mAt = static_cast<std::uint32_t>(held.mPlacements.size() + at) });
        std::ranges::sort(held.mByGate, [](const GateSpot& left, const GateSpot& right) {
            return left.mGate < right.mGate || (left.mGate == right.mGate && left.mAt < right.mAt);
        });

        // Where the game moved one before this cell was held. Nothing stands yet, so this only
        // places it.
        for (ReferenceWord::Moved& moved : mWord.getMoved())
            if (standAt(held, moved.mRefNum, &moved.mTransform, moved.mAway))
                moved.mHome = held.mCell;
    }

    bool CellPlacer::standAt(
        HeldCell& cell, const ESM::RefNum refnum, const osg::Matrixf* const transform, const bool away)
    {
        const auto [first, last]
            = std::ranges::equal_range(cell.mByReference, refnum, std::less<>{}, &ReferenceSpot::mRefNum);
        for (const ReferenceSpot& spot : std::ranges::subrange(first, last))
        {
            if (spot.mAt >= cell.mPlacements.size())
            {
                HeldLight& lamp = cell.mLights[spot.mAt - cell.mPlacements.size()];
                lamp.mPosition = Misc::WorldPosition(
                    osg::Vec3d(lamp.mAnchor) * osg::Matrixd(transform != nullptr ? *transform : lamp.mContent));
                lamp.mState.mAway = away;
                continue;
            }

            // Out of the top level and in again, because an instance stands where it was added.
            Placement& placement = cell.mPlacements[spot.mAt];
            const osg::Matrixf& reference = transform != nullptr ? *transform : cell.mPlaces[placement.mReference];
            drop(placement.mStood, mPlaced);
            placement.mStood.mTransform = standingOf(*placement.mModel, *placement.mPart, reference);
            placement.mState.mAway = away;
            restand(placement, spot.mAt < cell.mShown, mPlaced);

            // And turned where it stands now, on every walk after.
            const auto turned = std::ranges::lower_bound(cell.mTurned, spot.mAt, {}, &TurnedPlacement::mAt);
            if (turned != cell.mTurned.end() && turned->mAt == spot.mAt)
                turned->mReference = reference;
        }
        return first != last;
    }

    void CellPlacer::stand(Stood& stood, std::uint32_t& standing)
    {
        assert(!stood.isStanding() && "a thing stood twice");

        stood.mSlot = mScene.addInstance(MeshInstance{
            .mTransform = stood.mTransform,
            .mMesh = stood.mMesh,
            .mMaterial = stood.mMaterial,
            .mClockwise = stood.mClockwise,
            .mLampBody = stood.mLampBody,
            .mStander = Stander::Ring,
            .mKey = stood.mKey,
        });
        ++standing;
    }

    void CellPlacer::drop(Stood& stood, std::uint32_t& standing)
    {
        if (!stood.isStanding())
            return;

        mScene.dropInstance(stood.mSlot, Stander::Ring);
        stood.mSlot = sNoRow;
        --standing;
    }

    void CellPlacer::dropGround(HeldCell& cell)
    {
        HeldGround& ground = cell.mGround;
        if (!ground.mStands)
            return;

        drop(ground.mStood, mGroundPlaced);
        mGrounds.letGo(ground);
    }

    void CellPlacer::holdGrass(const PreparedGrass& grass, CellHolds& holds)
    {
        HeldGrass& held = mGrass.spare();
        held.mCell = grass.mCell;

        for (const PreparedRef& ref : grass.mRefs)
        {
            // A grass reference is no lamp and has no radius: the reader reads it with neither. No
            // script names one, so the game never moves one and none is named by its place.
            const PreparedModel& model = *grass.mModels[ref.mModel];
            appendPlacements(model, holds.knownOf(model), ref, 0, ReferenceState{ .mRefNum = ref.mRefNum },
                held.mPlacements, held.mTurned);
        }
        held.mModels.assign(grass.mModels.begin(), grass.mModels.end());

        mAsks.askFinest(held);
        mGrass.hold(held);
    }

    void CellPlacer::dropSlots()
    {
        for (HeldCell& cell : mCells)
            dropSlots(cell);
        for (HeldGrass& grass : mGrass)
            dropSlots(grass);
    }

    void CellPlacer::dropSlots(HeldGrass& grass)
    {
        for (Placement& placement : grass.mPlacements)
            drop(placement.mStood, mGrassPlaced);
        grass.mShown = false;
    }

    bool CellPlacer::showsGrass(const osg::Vec2i& cell, const WorldAround& around)
    {
        return around.mExterior && around.mGroundcoverReach > 0.0f
            && around.mWorld.mGrid.withinReach(cell, around.mEye, around.mGroundcoverReach);
    }

    void CellPlacer::dropSlots(HeldCell& cell)
    {
        for (std::size_t at = 0; at < cell.mShown; ++at)
            drop(cell.mPlacements[at].mStood, mPlaced);
        cell.mShown = 0;

        if (cell.mGround.mStands)
            drop(cell.mGround.mStood, mGroundPlaced);
    }

    RingStanding CellPlacer::countStanding(const osg::Vec2i& eye) const
    {
        // Each mesh at the nearest cell holding it, and standing where any placement of it stands anywhere.
        constexpr std::uint8_t sNowhere = std::numeric_limits<std::uint8_t>::max();
        static_assert(sRingDistances < sNowhere, "a distance told from a mesh no cell holds");
        const auto meshes = mScene.meshes().getRows();
        std::vector<std::uint8_t> nearest(meshes.size(), sNowhere);
        std::vector<bool> standing(meshes.size(), false);

        RingStanding counted;
        for (const HeldCell& cell : mCells)
        {
            const std::int32_t away = std::max(std::abs(cell.mCell.x() - eye.x()), std::abs(cell.mCell.y() - eye.y()));
            const auto distance
                = static_cast<std::uint8_t>(std::min(static_cast<std::size_t>(away), sRingDistances - 1));
            RingDistance& at = counted.mByDistance[distance];
            for (const Placement& placement : cell.mPlacements)
            {
                const bool stood = placement.mStood.isStanding();
                ++at.mPlacements;
                at.mPlacementsStanding += stood ? 1 : 0;
                const MeshIndex mesh = placement.mStood.mMesh;
                assert(meshes.holds(mesh) && "a placement of a mesh the scene does not hold");
                nearest[mesh.at()] = std::min(nearest[mesh.at()], distance);
                standing[mesh.at()] = standing[mesh.at()] || stood;
            }
        }

        for (const MeshIndex mesh : everyRow<MeshIndex>(meshes.size()))
        {
            if (nearest[mesh.at()] == sNowhere)
                continue;
            RingDistance& at = counted.mByDistance[nearest[mesh.at()]];
            const std::uint32_t vertices = meshes[mesh].mVertices.mCount;
            const bool stood = standing[mesh.at()];
            ++at.mMeshes;
            at.mVertices += vertices;
            at.mMeshesStanding += stood ? 1 : 0;
            at.mVerticesStanding += stood ? vertices : 0;
        }
        return counted;
    }

    bool CellPlacer::standsAsHeld(const WorldAround& around) const
    {
        for (const HeldCell& cell : mCells)
            if (!standsAsHeld(cell, around))
                return false;
        for (const HeldGrass& grass : mGrass)
            if (!standsAsHeld(grass, around))
                return false;

        return standsNoMore();
    }

    bool CellPlacer::standsAs(const Stood& stood, const bool wanted) const
    {
        if (wanted != stood.isStanding())
            return false;
        if (!wanted)
            return true;

        const auto placed = mScene.placements().getRows();
        if (!placed.holds(stood.mSlot))
            return false;

        const MeshInstance& standing = placed[stood.mSlot].mInstance;
        return mScene.placements().isPlaced(stood.mSlot) && standing.mStander == Stander::Ring
            && standing.mMesh == stood.mMesh && standing.mMaterial == stood.mMaterial
            && standing.mTransform == stood.mTransform;
    }

    bool CellPlacer::standsAsHeld(const HeldGrass& grass, const WorldAround& around) const
    {
        const bool shown = showsGrass(grass.mCell, around);
        if (shown != grass.mShown)
            return false;

        return std::all_of(grass.mPlacements.begin(), grass.mPlacements.end(),
            [&](const Placement& placement) { return standsAs(placement.mStood, shown && mWord.stands(placement)); });
    }

    bool CellPlacer::standsAsHeld(const HeldCell& cell, const WorldAround& around) const
    {
        const bool inReach
            = around.mExterior && around.mWorld.mGrid.withinReach(cell.mCell, around.mEye, around.mReach);
        const bool shown = inReach && !inActiveGrid(cell.mCell, around.mActiveGrid);
        if (!shown && cell.mShown != 0)
            return false;

        for (std::size_t at = 0; at < cell.mPlacements.size(); ++at)
        {
            const Placement& placement = cell.mPlacements[at];
            if (!standsAs(placement.mStood, at < cell.mShown && mWord.stands(placement)))
                return false;
        }

        if (cell.mGround.mStands && !standsAs(cell.mGround.mStood, inReach))
            return false;

        return true;
    }

    std::span<const Placement> CellPlacer::placementsIn(const osg::Vec2i& cell) const
    {
        const HeldCell* const found = mCells.find(cell);
        if (found == nullptr)
            return {};
        return found->mPlacements;
    }

    bool CellPlacer::standsGround(const osg::Vec2i& cell) const
    {
        const HeldCell* const found = mCells.find(cell);
        return found != nullptr && found->mGround.mStood.isStanding();
    }

    bool CellPlacer::standsNoMore() const
    {
        std::uint32_t standing = 0;
        mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
            standing += row.mInstance.mStander == Stander::Ring ? 1u : 0u;
        });

        return standing == getPlaced() + getGroundPlaced() + getGrassPlaced();
    }

    std::uint32_t CellPlacer::place(
        const WorldAround& around, const std::span<const osg::Vec3f> predicted, const std::optional<ViewBasis>& eye)
    {
        const bool sightMoved = around.mSight != mSight;
        mSight = around.mSight;
        mEye = eye;

        std::uint32_t lit = 0;
        for (HeldCell& cell : mCells)
        {
            mAsks.askByDistance(cell, around, predicted, sightMoved);
            turn(cell.mPlacements, cell.mTurned);
            lit += place(cell, around);
        }

        // What a walk touches is a cell's grass crossing the reach, and nothing on a standing frame.
        for (HeldGrass& grass : mGrass)
        {
            turn(grass.mPlacements, grass.mTurned);
            const bool shown = showsGrass(grass.mCell, around);
            if (shown == grass.mShown)
                continue;

            if (!shown)
            {
                dropSlots(grass);
                continue;
            }

            for (Placement& placement : grass.mPlacements)
                restand(placement, true, mGrassPlaced);
            grass.mShown = true;
        }

        return lit;
    }

    std::uint32_t CellPlacer::place(HeldCell& cell, const WorldAround& around)
    {
        const bool inReach = around.mWorld.mGrid.withinReach(cell.mCell, around.mEye, around.mReach);

        // The ground stands inside the active grid too: the game builds none for this
        // renderer, so what a cell's land says is stood here wherever the cell is.
        if (cell.mGround.mStands)
        {
            HeldGround& ground = cell.mGround;

            if (inReach && !ground.mStood.isStanding())
                stand(ground.mStood, mGroundPlaced);
            else if (!inReach)
                drop(ground.mStood, mGroundPlaced);

            // A cell crossing the grid's edge shades the other way from now on. **The composite it
            // holds stays**: it is the stack's sum on either side of the edge, and only which hits
            // read it changes.
            const Material& stood = mScene.materials().getRows()[ground.mStood.mMaterial];
            if (const GroundFlattening wanted = GroundAdopter::flatteningOf(cell.mCell, stood, around);
                wanted != stood.mFlatten)
            {
                Material given = stood;
                given.mFlatten = wanted;
                mScene.setMaterial(ground.mStood.mMaterial, given);
            }
        }

        const bool shown = inReach && !inActiveGrid(cell.mCell, around.mActiveGrid);

        // The paging's own rule: a reference is placed while its scaled radius clears the size
        // threshold at the eye's distance to its cell. The placements are sorted largest first, so
        // what clears is a prefix and where it ends is one search — and what this walk touches is
        // what entered or left that prefix since the last one, which on a standing frame is nothing.
        const float threshold
            = shown ? mMinSize * around.mWorld.mGrid.chebyshevDistanceTo(cell.mCell, around.mEye) : 0.0f;
        const float threshold2 = threshold * threshold;

        const std::span<Placement> placements = cell.mPlacements;
        const auto clears
            = [threshold2](const Placement& placement) { return placement.mRadius * placement.mRadius >= threshold2; };
        const std::size_t wanted = shown
            ? static_cast<std::size_t>(
                  std::partition_point(placements.begin(), placements.end(), clears) - placements.begin())
            : 0;

        for (std::size_t at = cell.mShown; at < wanted; ++at)
            if (mWord.stands(placements[at]))
                stand(placements[at].mStood, mPlaced);
        for (std::size_t at = wanted; at < cell.mShown; ++at)
            drop(placements[at].mStood, mPlaced);
        cell.mShown = wanted;

        // On every walk rather than kept, because the walk empties the lights and a flame is a
        // function of the hour; what is kept is the record.
        if (!shown)
            return 0;

        std::uint32_t lit = 0;
        for (const HeldLight& lamp : cell.mLights)
        {
            if (!mWord.standsBy(lamp.mState))
                continue;

            const Result<std::optional<Light>, std::string_view> light
                = makeLight(lamp.mRecord, mScene.getOrigin().about(lamp.mPosition), around.mSimulationTime,
                    static_cast<std::int32_t>(lamp.mState.mRefNum.mIndex));
            // The reader refused a record no light is made of; what is left to refuse is a place the game moved the
            // lamp to, finite and past what a float adds its anchor to.
            if (!light.isOk())
            {
                mScene.refusals().refuse(Refused::Lamp, RefNumName(lamp.mState.mRefNum).get(), light.error());
                continue;
            }
            if (!light.value().has_value())
                continue;

            // Of every class, as a light made by hand is: the ring stands under no node whose class a view hides.
            Light stood = *light.value();
            stood.mTraits = Shaders::lightTraits(
                lamp.mBodiless ? Shaders::LIGHT_BODILESS : Shaders::LIGHT_LAMP, Shaders::MASK_EVERY_CLASS);
            mScene.addLight(stood);
            ++lit;
        }

        return lit;
    }
}
