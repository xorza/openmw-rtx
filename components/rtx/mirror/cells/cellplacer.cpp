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
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include <osg/Matrixd>
#include <osg/Matrixf>

#include <components/misc/result.hpp>
#include <components/rtx/common/finite.hpp>
#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>
#include <components/rtx/mirror/reading/billboardfacing.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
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

#include "cellholds.hpp"
#include "heldcell.hpp"
#include "heldgrass.hpp"
#include "stood.hpp"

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

        /// What the game says of a plant, which is nothing: no script names a reference of a groundcover file.
        constexpr ReferenceState sUnspoken{};

        /// Notes that the placement `held`, a cell or its grass, holds next turns to the eye, where its part does.
        template <class Held>
        void noteTurn(Held& held, const PreparedModel& model, const PreparedPart& part, const PreparedRef& ref)
        {
            if (part.mTurns.has_value())
                held.mTurned.push_back(TurnedPlacement{ .mAt = static_cast<std::uint32_t>(held.mPlacements.size()),
                    .mModel = &model,
                    .mPart = &part,
                    .mReference = ref.mTransform });
        }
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

        // Nothing to restand of a lamp: `place` builds every lamp's light again on every walk, and reads the gate then.
        for (HeldCell& cell : mCells)
        {
            const auto gated = std::ranges::equal_range(cell.mByGate, gate, std::less<>{},
                [&](const std::uint32_t reference) { return cell.mReferences[reference].mState.mGate; });
            for (const std::uint32_t reference : gated)
                restand(cell, cell.mReferences[reference]);
        }
    }

    void CellPlacer::setNightDay(const NightDayMode mode)
    {
        if (!mWord.setNightDay(mode))
            return;

        // One frame restands every switched placement held, as the game turns every switch of its own cells on that
        // frame. Every cell, because none is indexed by its modes: the mode moves rarely enough that the walk is
        // cheaper than an index kept for it.
        for (HeldCell& cell : mCells)
            for (std::size_t at = 0; at < cell.mShown; ++at)
                if (Placement& placement = cell.mPlacements[at]; !placement.mModes.isEvery())
                    restand(
                        placement.mStood, mWord.stands(placement.mModes, cell.referenceOf(placement).mState), mPlaced);
        for (HeldGrass& grass : mGrass)
            if (grass.mShown)
                for (GrassPlacement& placement : grass.mPlacements)
                    if (!placement.mModes.isEvery())
                        restand(placement.mStood, mWord.stands(placement.mModes, sUnspoken), mGrassPlaced);
    }

    std::span<const std::uint32_t> CellPlacer::referencesOf(const HeldCell& cell, const ESM::RefNum refnum)
    {
        const auto found = std::ranges::equal_range(cell.mByRefNum, refnum, std::less<>{},
            [&](const std::uint32_t reference) { return cell.mReferences[reference].mState.mRefNum; });
        return std::span<const std::uint32_t>(found.begin(), found.end());
    }

    template <class Match, class Change>
    void CellPlacer::changeReferencesWhere(Match match, Change change)
    {
        for (HeldCell& cell : mCells)
            for (HeldReference& reference : cell.mReferences)
                if (match(reference.mState))
                {
                    change(reference.mState);
                    restand(cell, reference);
                }
    }

    template <class Change>
    void CellPlacer::changeReference(const ESM::RefNum refnum, Change change)
    {
        for (HeldCell& cell : mCells)
            for (const std::uint32_t at : referencesOf(cell, refnum))
            {
                HeldReference& reference = cell.mReferences[at];
                change(reference.mState);
                restand(cell, reference);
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

    void CellPlacer::restand(Stood& stood, const bool wanted, std::uint32_t& standing)
    {
        if (wanted && !stood.isStanding())
            stand(stood, standing);
        else if (!wanted)
            drop(stood, standing);
    }

    void CellPlacer::restand(HeldCell& cell, const HeldReference& reference)
    {
        // What the size rule shows of it and no more: the rest stands when the rule admits it (`place`).
        const std::size_t last = std::min<std::size_t>(reference.mFirst + reference.mCount, cell.mShown);
        for (std::size_t at = reference.mFirst; at < last; ++at)
        {
            Placement& placement = cell.mPlacements[at];
            restand(placement.mStood, mWord.stands(placement.mModes, reference.mState), mPlaced);
        }
    }

    void CellPlacer::collectStanding(std::vector<ESM::RefNum>& into) const
    {
        for (const HeldCell& cell : mCells)
            for (std::size_t at = 0; at < cell.mShown; ++at)
                if (cell.mPlacements[at].mStood.isStanding())
                    into.push_back(cell.referenceOf(cell.mPlacements[at]).mState.mRefNum);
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
        for (const HeldReference& reference : cell.mReferences)
            verdictOn(reference.mState);

        // By their numbers, where the references stand by the size rule's order.
        std::sort(into.begin() + static_cast<std::ptrdiff_t>(first), into.end(),
            [](const GateVerdict& left, const GateVerdict& right) { return left.mRefNum < right.mRefNum; });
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

    template <class Stand>
    void CellPlacer::forEachPartOf(
        const PreparedModel& model, const CellHolds::HeldModel& adopted, const PreparedRef& ref, Stand stand) const
    {
        for (std::size_t at = 0; at < adopted.mParts.size(); ++at)
        {
            // **A part whose mesh the walk refused stands nowhere** (`MeshResolver::adopt`): it has no row to place,
            // and its hold goes back with its model's (`CellHolds::releaseParts`). Its key is its part's index, so
            // the parts after it keep theirs.
            if (adopted.mParts[at].mMesh == sNoRow)
                continue;

            const PreparedPart& part = model.mParts[at];
            stand(
                Stood{
                    .mMesh = adopted.mParts[at].mMesh,
                    .mMaterial = adopted.mParts[at].mMaterial,
                    .mTransform = standingOf(model, part, ref.mTransform),
                    .mLampBody = ref.mLampBody,
                    .mClockwise = part.mClockwise,
                    .mKey = placementKeyOf(PlacementKeyKind::Referenced,
                        { ref.mRefNum.mIndex, std::bit_cast<std::uint32_t>(ref.mRefNum.mContentFile),
                            static_cast<std::uint32_t>(at) }),
                },
                at);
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

    template <class Row>
    void CellPlacer::turn(const std::span<Row> placements, const std::span<const TurnedPlacement> turned)
    {
        for (const TurnedPlacement& one : turned)
        {
            Stood& stood = placements[one.mAt].mStood;
            stood.mTransform = standingOf(*one.mModel, *one.mPart, one.mReference);
            if (stood.isStanding())
                mScene.placements().move(stood.mSlot, stood.mTransform, Stander::Ring);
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
        held.mReferences.clear();
        held.mPlacements.clear();
        held.mTurned.clear();
        held.mLights.clear();

        for (const PreparedRef& ref : cell.mRefs)
        {
            const PreparedModel& model = *cell.mModels[ref.mModel];
            const auto reference = static_cast<std::uint32_t>(held.mReferences.size());
            const auto first = static_cast<std::uint32_t>(held.mPlacements.size());
            forEachPartOf(model, holds.knownOf(model), ref, [&](const Stood& stood, const std::size_t at) {
                const PreparedPart& part = model.mParts[at];
                noteTurn(held, model, part, ref);
                assert(at < PreparedModel::sPartsMost && "a model of more parts than a placement names");
                held.mPlacements.push_back(Placement{ .mStood = stood,
                    .mReference = reference,
                    .mPart = static_cast<std::uint16_t>(at),
                    .mModes = part.mModes });
            });
            assert(held.mPlacements.size() - first <= PreparedModel::sPartsMost
                && "a reference of more placements than its row counts");
            held.mReferences.push_back(HeldReference{
                .mState = mWord.heard(ref.mRefNum, ref.mGate),
                .mRadius = ref.mRadius,
                .mModel = &model,
                .mFirst = first,
                .mCount = static_cast<std::uint16_t>(held.mPlacements.size() - first),
                .mContent = ref.mTransform,
            });
        }

        // Largest first, as the reader sorted the references, so the size rule's answer is a prefix on every walk.
        assert(std::ranges::is_sorted(held.mReferences, std::ranges::greater{}, &HeldReference::mRadius)
            && "a cell's references read out of the size rule's order");
        held.show(0);
        assert(std::ranges::is_sorted(held.mTurned, std::ranges::less{}, &TurnedPlacement::mAt)
            && "a cell's turned placements out of their slots' order, which `standAt` searches");

        // By their numbers, the references that stand a model first: a lamp is found among them, or is a reference
        // of its own behind them, with no placement.
        const auto byRefNum = [&](const std::uint32_t left, const std::uint32_t right) {
            return held.mReferences[left].mState.mRefNum < held.mReferences[right].mState.mRefNum;
        };
        const auto index = [&] {
            held.mByRefNum.resize(held.mReferences.size());
            std::iota(held.mByRefNum.begin(), held.mByRefNum.end(), std::uint32_t{ 0 });
            std::ranges::sort(held.mByRefNum, byRefNum);
        };
        index();
        assert(std::ranges::adjacent_find(held.mByRefNum, std::ranges::equal_to{},
                   [&](const std::uint32_t reference) { return held.mReferences[reference].mState.mRefNum; })
                == held.mByRefNum.end()
            && "a cell read with one reference twice");
        const std::size_t modelled = held.mReferences.size();
        for (const PreparedLight& lamp : cell.mLights)
        {
            const std::span<const std::uint32_t> found = referencesOf(held, lamp.mRefNum);
            std::uint32_t reference = 0;
            if (!found.empty())
            {
                reference = found.front();
                assert(held.mReferences[reference].mContent == lamp.mTransform
                    && "a lamp read at another place than its model");
            }
            else
            {
                reference = static_cast<std::uint32_t>(held.mReferences.size());
                held.mReferences.push_back(HeldReference{
                    .mState = mWord.heard(lamp.mRefNum, lamp.mGate),
                    .mFirst = static_cast<std::uint32_t>(held.mPlacements.size()),
                    .mContent = lamp.mTransform,
                });
            }
            assert(!held.mReferences[reference].mLight.has_value() && "a reference with two lamps");
            held.mReferences[reference].mLight = static_cast<std::uint32_t>(held.mLights.size());
            HeldLight& stood = held.mLights.emplace_back(HeldLight{
                .mAnchor = lamp.mAnchor,
                .mRecord = lamp.mRecord,
                .mReference = reference,
                .mBodiless = lamp.mBodiless,
                .mGlowRadius = lamp.mGlowRadius,
            });
            stood.standAt(lamp.mTransform);
        }
        if (held.mReferences.size() != modelled)
            index();

        held.mByGate.clear();
        for (std::uint32_t at = 0; at < held.mReferences.size(); ++at)
            if (held.mReferences[at].mState.mGate != Terrain::sNoGate)
                held.mByGate.push_back(at);
        std::ranges::sort(held.mByGate, std::ranges::less{},
            [&](const std::uint32_t reference) { return held.mReferences[reference].mState.mGate; });

        // Where the game moved one before this cell was held. Nothing stands yet, so this only
        // places it.
        for (ReferenceWord::Moved& moved : mWord.getMoved())
            if (standAt(held, moved.mRefNum, &moved.mTransform, moved.mAway))
                moved.mHome = held.mCell;
    }

    bool CellPlacer::standAt(
        HeldCell& cell, const ESM::RefNum refnum, const osg::Matrixf* const transform, const bool away)
    {
        const std::span<const std::uint32_t> found = referencesOf(cell, refnum);
        for (const std::uint32_t at : found)
        {
            HeldReference& reference = cell.mReferences[at];
            const osg::Matrixf& place = transform != nullptr ? *transform : reference.mContent;
            reference.mState.mAway = away;
            if (reference.mLight.has_value())
            {
                HeldLight& lamp = cell.mLights[*reference.mLight];
                lamp.standAt(place);
            }

            for (std::uint32_t slot = reference.mFirst; slot < reference.mFirst + reference.mCount; ++slot)
            {
                // Out of the top level and in again, because an instance stands where it was added.
                Placement& placement = cell.mPlacements[slot];
                drop(placement.mStood, mPlaced);
                placement.mStood.mTransform
                    = standingOf(*reference.mModel, reference.mModel->mParts[placement.mPart], place);

                // And turned where it stands now, on every walk after.
                const auto turned = std::ranges::lower_bound(cell.mTurned, slot, {}, &TurnedPlacement::mAt);
                if (turned != cell.mTurned.end() && turned->mAt == slot)
                    turned->mReference = place;
            }
            restand(cell, reference);
        }
        return !found.empty();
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
            forEachPartOf(model, holds.knownOf(model), ref, [&](const Stood& stood, const std::size_t at) {
                const PreparedPart& part = model.mParts[at];
                noteTurn(held, model, part, ref);
                held.mPlacements.push_back(GrassPlacement{ .mStood = stood, .mModes = part.mModes });
            });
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
        if (!grass.mShown)
            return;

        for (GrassPlacement& placement : grass.mPlacements)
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
        cell.show(0);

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

        return std::ranges::all_of(grass.mPlacements, [&](const GrassPlacement& placement) {
            return standsAs(placement.mStood, shown && mWord.stands(placement.mModes, sUnspoken));
        });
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
            if (!standsAs(placement.mStood,
                    at < cell.mShown && mWord.stands(placement.mModes, cell.referenceOf(placement).mState)))
                return false;
        }

        if (cell.mGround.mStands && !standsAs(cell.mGround.mStood, inReach))
            return false;

        return true;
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
            turn(std::span<Placement>(cell.mPlacements), cell.mTurned);
            lit += place(cell, around);
        }

        // What a walk touches is a cell's grass crossing the reach, and nothing on a standing frame.
        for (HeldGrass& grass : mGrass)
        {
            turn(std::span<GrassPlacement>(grass.mPlacements), grass.mTurned);
            const bool shown = showsGrass(grass.mCell, around);
            if (shown == grass.mShown)
                continue;

            if (!shown)
            {
                dropSlots(grass);
                continue;
            }

            for (GrassPlacement& placement : grass.mPlacements)
                restand(placement.mStood, mWord.stands(placement.mModes, sUnspoken), mGrassPlaced);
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
        // what clears is a prefix and where it ends is one search — made only once the threshold has left the two
        // radii the last answer stood between (`HeldCell::mShownAt`) — and what this walk touches is
        // what entered or left that prefix since the last one, which on a standing frame is nothing.
        const std::span<Placement> placements = cell.mPlacements;
        std::size_t wanted = 0;
        if (shown)
        {
            const float threshold = mMinSize * around.mWorld.mGrid.chebyshevDistanceTo(cell.mCell, around.mEye);
            const float threshold2 = threshold * threshold;
            const auto clears = [&](const Placement& placement) {
                const float radius = cell.referenceOf(placement).mRadius;
                return radius * radius >= threshold2;
            };
            wanted = cell.mHiddenAt < threshold2 && threshold2 <= cell.mShownAt
                ? cell.mShown
                : static_cast<std::size_t>(
                      std::partition_point(placements.begin(), placements.end(), clears) - placements.begin());
        }

        if (wanted != cell.mShown)
        {
            for (std::size_t at = cell.mShown; at < wanted; ++at)
                if (mWord.stands(placements[at].mModes, cell.referenceOf(placements[at]).mState))
                    stand(placements[at].mStood, mPlaced);
            for (std::size_t at = wanted; at < cell.mShown; ++at)
                drop(placements[at].mStood, mPlaced);
            cell.show(wanted);
        }

        // On every walk rather than kept, because the walk empties the lights and a flame is a
        // function of the hour; what is kept is the record.
        if (!shown)
            return 0;

        std::uint32_t lit = 0;
        for (const HeldLight& lamp : cell.mLights)
        {
            const ReferenceState& state = cell.mReferences[lamp.mReference].mState;
            if (!mWord.standsBy(state))
                continue;

            const Result<std::optional<Light>, std::string_view> light
                = makeLight(lamp.mRecord, mScene.getOrigin().about(lamp.mPosition), around.mSimulationTime,
                    static_cast<std::int32_t>(state.mRefNum.mIndex));
            // The reader refused a record no light is made of; what is left to refuse is a place the game moved the
            // lamp to, finite and past what a float adds its anchor to.
            if (!light.isOk())
            {
                mScene.refusals().refuse(Refused::Lamp, RefNumName(state.mRefNum).get(), light.error());
                continue;
            }
            if (!light.value().has_value())
                continue;

            // Of every class, as a light made by hand is: the ring stands under no node whose class a view hides.
            Light stood = *light.value();
            if (lamp.mGlowRadius.has_value())
                capShadow(stood, *lamp.mGlowRadius * lamp.mScale);
            stood.mTraits = Shaders::lightTraits(
                lamp.mBodiless ? Shaders::LIGHT_BODILESS : Shaders::LIGHT_LAMP, Shaders::MASK_EVERY_CLASS);
            mScene.addLight(stood);
            ++lit;
        }

        return lit;
    }
}
