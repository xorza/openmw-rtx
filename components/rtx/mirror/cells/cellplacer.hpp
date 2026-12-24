#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec4i>

#include <components/esm3/refnum.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/scratch.hpp>
#include <components/rtx/common/slots.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/image/specularlayout.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>
#include <components/rtx/mirror/extractionstats.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/worldtransform.hpp>
#include <components/terrain/pagedcellref.hpp>

#include "cellholds.hpp"
#include "cellrows.hpp"
#include "groundadopter.hpp"
#include "heldcell.hpp"
#include "heldgrass.hpp"
#include "referenceword.hpp"
#include "ringasks.hpp"
#include "ringstanding.hpp"
#include "stood.hpp"
#include "worldaround.hpp"

namespace Rtx
{
    class CellHolds;
    class SceneDesc;
    struct PreparedCell;
    struct PreparedGrass;

    /// Where a moved reference stands against the cell its content placed it in: there, or away in another, which the
    /// game shows once that cell is loaded (`CellPlacer::moveReference`).
    enum class ReferenceStands : std::uint8_t
    {
        InItsCell,
        Away,
    };

    /// What a gate that decided says of one reference: whether it stands.
    struct GateVerdict
    {
        ESM::RefNum mRefNum;
        bool mStands = false;
    };

    /// The cells the ring holds, and where they stand: which of their placements are in the top
    /// level, by the rings and the size rule, and how their ground shades, by the grid. `CellStreamer`
    /// decides what is prepared and adopted; this holds it and decides what of it stands. What the game says
    /// of a reference is `ReferenceWord`'s, which this applies to the cells held; a ground's rows are
    /// `GroundAdopter`'s and the asks by distance `RingAsks`'.
    class CellPlacer
    {
    public:
        explicit CellPlacer(SceneDesc& scene)
            : mScene(scene)
            , mGrounds(scene)
            , mAsks(scene)
        {
        }

        /// The size rule's constant: a reference is placed while its scaled radius is at least this
        /// times the eye's distance to its cell. `object paging min size`, told rather than asked
        /// because this library reads no settings.
        void setMinSize(float minSize) { mMinSize = minSize; }

        /// What the game says of one reference, which the content files cannot: a script has
        /// disabled it, or enabled it again. Applied to the cells held at once, its placements and
        /// its lamp's light, because `place` walks only what the size rule changed since the last
        /// frame. Remembered for the cells not yet held, which arrive with the flag set.
        void setReferenceEnabled(ESM::RefNum refnum, bool enabled);

        /// The game deleted the reference, so it is never stood again whatever a script says of it
        /// afterwards, and a `setReferenceEnabled(refnum, true)` does not undo it. Dropped from the
        /// cells held at once, and kept out of the cells not yet held.
        void blacklistReference(ESM::RefNum refnum);

        /// The game holds the reference at `place` now: moved, turned or scaled, as a script swings a street lantern in
        /// the wind and a save keeps where it swung to. Its placements and its lamp's light stand there from now on, in
        /// the cells held at once and in the cells not yet held, and nowhere where it stands away, moved into another
        /// cell than the content's, which is the game's to show once loaded. Upstream's paging leaves such a reference
        /// out of the distance altogether. The size rule keeps reading the content's scale, which the radius was sorted
        /// by.
        void moveReference(ESM::RefNum refnum, const ReferencePlace& place, ReferenceStands stands);

        /// What a visibility gate says of the references behind it, for the cells no one has
        /// loaded: stand, stand not, or stand by what the game says of each. Applied to the cells
        /// held at once, as a script's word is, and remembered for the cells not yet held. A gate
        /// never told keeps its references down.
        void setGate(std::uint32_t gate, Terrain::GateState state);

        /// Which child the world's day-night switches show, for the placements a switch shows in
        /// some modes and not others. Applied to the cells held at once, as a gate is, and
        /// remembered for the cells not yet held.
        void setNightDay(NightDayMode mode);

        /// Forgets everything a script said and everything the game blacklisted or moved: the world
        /// is cleared for a new game or a saved one, and what was kept out of the old one stands in
        /// the new, where the content places it. Every reference kept out of the cells held stands
        /// again at once, as `setReferenceEnabled` would stand each.
        void forgetReferences();

        /// Holds `cell` from now on: its ground adopted into the scene on rows held on the scene,
        /// and a placement a part of each model, as `holds` adopted its models. `around` says
        /// whether the ground shades from its stack. Nothing stands until a `place`.
        void holdCell(const PreparedCell& cell, const WorldAround& around, ExtractionStats& stats, CellHolds& holds);

        /// Whether a cell at `cell` is held.
        bool holds(const osg::Vec2i& cell) const { return mCells.contains(cell); }

        /// Holds every held cell's ground at the tier `tierOf(cell)` answers: `Shown` in the band a load waits on,
        /// `Hidden` in a predicted band, `Kept` past the bands or with the eye indoors, so the plan lowers and leaves
        /// what is further from being seen first.
        template <class TierOf>
        void retierGrounds(TierOf tierOf)
        {
            for (HeldCell& cell : mCells)
                mGrounds.retier(cell.mGround, tierOf(cell.mCell));
        }

        /// `retierGrounds` for the held cell at `cell` alone, as it is adopted: its ground is held `Kept` until this.
        void retierGround(const osg::Vec2i& cell, HoldTier tier);

        /// The tier the ground of the cell at `cell` is held at, `Unheld` where none stands.
        HoldTier getGroundTier(const osg::Vec2i& cell) const;

        /// Holds the groundcover of `grass.mCell` from now on: a placement a part of each plant, as
        /// `holds` adopted its models. Nothing stands until a `place`.
        void holdGrass(const PreparedGrass& grass, CellHolds& holds);

        /// Whether the groundcover of the cell at `cell` is held.
        bool holdsGrass(const osg::Vec2i& cell) const { return mGrass.contains(cell); }

        /// `dropUnless` for the cells' groundcover: its placements out of the top level, then
        /// `letGo(grass)`, and its vectors kept for the next.
        /// @return how many went.
        template <class Keep, class LetGo>
        std::size_t dropGrassUnless(Keep keep, LetGo letGo)
        {
            return dropHeldUnless(mGrass, keep, letGo);
        }

        /// Whether the ground of the cell at `cell` stands in the top level: held, read with land,
        /// and in the reach.
        bool standsGround(const osg::Vec2i& cell) const;

        /// The placements of the cell at `cell`, standing or not, and none where it is not held.
        const HeldCell* heldCellAt(const osg::Vec2i& cell) const { return mCells.find(cell); }

        /// Lets go of every held cell `keep` refuses: its placements out of the top level, then
        /// `letGo(cell)` — for what the ring lent it — then its ground and its rows, whose sweep
        /// after this walk frees them. The cell's vectors are kept for the next one.
        /// @return how many cells went.
        template <class Keep, class LetGo>
        std::size_t dropUnless(Keep keep, LetGo letGo)
        {
            return dropHeldUnless(mCells, keep, letGo);
        }

        /// Takes every held cell's placements and groundcover out of the top level, keeping the cells.
        void dropSlots();

        /// Places and drops every held cell by the reach and the size rule, flattens its ground by the grid, and stands
        /// the lamps nothing the game says keeps down, where the cell is in reach and outside the grid (the game's own
        /// graph carries the lamps inside it, and a lantern must not be counted twice). Stands a cell's groundcover
        /// whole within `WorldAround::mGroundcoverReach`, the active grid included, whose cells the game stands no
        /// grass in for this renderer, and drops it whole past it. A cell asks its materials from the nearest of the
        /// eye and `predicted`'s centres, so a predicted band's land arrives whole and does not sharpen as the eye
        /// comes.
        ///
        /// **Every placement under a billboard turned to `eye` first**, the eye the frame's walk turns the graph's to
        /// (`facingEye`), so one the game loads faces where it faced, and one that stands this walk stands turned.
        /// Nothing turns where there is no eye, and a billboard stands at the rotation its file was authored with.
        /// @return how many lamps were stood.
        std::uint32_t place(
            const WorldAround& around, std::span<const osg::Vec3f> predicted, const std::optional<ViewBasis>& eye);

        /// Appends the reference number of every static standing in the top level.
        void collectStanding(std::vector<ESM::RefNum>& into) const;

        /// Appends a verdict for every reference behind a gate that decided, once each per cell, in every held cell of
        /// the active grid. **Where the cell is active the game has run the reference's script**, so the verdict is
        /// what the script left it as; otherwise the gate's run is not the script's first frame and the distance shows
        /// a stage the cell takes down as it loads.
        void collectGateVerdicts(const osg::Vec4i& activeGrid, std::vector<GateVerdict>& into) const;

        /// How many statics, how many grounds and how many plants' parts stand in the top level.
        std::uint32_t getPlaced() const { return mPlaced; }
        std::uint32_t getGroundPlaced() const { return mGroundPlaced; }
        std::uint32_t getGrassPlaced() const { return mGrassPlaced; }

        std::size_t getHeldCount() const { return mCells.size(); }
        std::size_t getGrassHeldCount() const { return mGrass.size(); }

        /// Whether the top level holds exactly what the held cells say it should, by the rings and the size rule as
        /// `around` stands now: every placement the rule admits and no script disabled has a slot holding its mesh and
        /// material under the ring's own name; every other placement has none; the ground stands in the reach and
        /// nowhere else; no slot under the ring's name is one no cell holds. What `place` keeps, asked after it, for an
        /// assert.
        bool standsAsHeld(const WorldAround& around) const;

        /// What the held cells hold against what stands, by each cell's distance from `eye`, the eye's cell. A walk
        /// of every placement, for a report.
        RingStanding countStanding(const osg::Vec2i& eye) const;

    private:
        /// `dropUnless` and `dropGrassUnless`, over `held`, each row that went left spare with its vectors' room; a
        /// cell's ground goes after `letGo` too.
        template <class Held, class Keep, class LetGo>
        std::size_t dropHeldUnless(CellRows<Held>& held, Keep keep, LetGo letGo);

        /// Calls `stand(stood, at)` for each part of `model` as `adopted` stands it where `ref` stands the model, `at`
        /// the part's index: what a cell's references and a cell's grass share. A part whose mesh the walk refused
        /// is none.
        template <class Stand>
        void forEachPartOf(
            const PreparedModel& model, const CellHolds::HeldModel& adopted, const PreparedRef& ref, Stand stand) const;

        /// Where `part` of `model` stands while its reference stands at `reference`: its place in the model, turned to
        /// the last eye where it stands under a billboard.
        WorldTransform standingOf(
            const PreparedModel& model, const PreparedPart& part, const osg::Matrixf& reference) const;

        /// Turns each of `turned`'s placements in `placements`, a cell's or its grass's, to the last eye, and moves
        /// those that stand.
        template <class Row>
        void turn(std::span<Row> placements, std::span<const TurnedPlacement> turned);

        /// Fills `held.mReferences` from the cell's references, each with what the game said of it, and
        /// `held.mPlacements` with one per part of each model as `holds` adopted it, in the reader's order for
        /// `place`; and `held.mLights` from the cell's lamps, each on its reference.
        void adoptPlacements(const PreparedCell& cell, HeldCell& held, CellHolds& holds);

        /// Lets a cell's ground go: its slot and its rows.
        void dropGround(HeldCell& cell);

        /// Takes a cell's placements out of the top level, keeping the cell.
        void dropSlots(HeldCell& cell);

        std::uint32_t place(HeldCell& cell, const WorldAround& around);

        void collectGateVerdicts(const HeldCell& cell, std::vector<GateVerdict>& into) const;

        /// `standsAsHeld` for one cell.
        bool standsAsHeld(const HeldCell& cell, const WorldAround& around) const;

        /// `standsAsHeld` for one cell's groundcover.
        bool standsAsHeld(const HeldGrass& grass, const WorldAround& around) const;

        /// Whether a cell's groundcover stands where the eye is now.
        static bool showsGrass(const osg::Vec2i& cell, const WorldAround& around);

        /// Takes a cell's groundcover out of the top level, keeping it.
        void dropSlots(HeldGrass& grass);

        /// Whether `stood` stands exactly where it says, under the ring's own name, or stands nowhere
        /// where `wanted` is false.
        bool standsAs(const Stood& stood, bool wanted) const;

        /// Whether the top level holds exactly `getPlaced() + getGroundPlaced()` slots under the
        /// ring's name: a slot the ring stood and lost track of would stand for ever, and only a
        /// count of the table can see one.
        bool standsNoMore() const;

        /// Calls `change(state)` for every reference in the cells held whose state `match`es, and restands its
        /// placements. Its lamp reads the state on the next walk.
        template <class Match, class Change>
        void changeReferencesWhere(Match match, Change change);

        /// The same for `refnum` alone, found through each cell's `HeldCell::mByRefNum`.
        template <class Change>
        void changeReference(ESM::RefNum refnum, Change change);

        /// The references of `cell` numbered `refnum`, as indices into `HeldCell::mReferences`: one, or none.
        static std::span<const std::uint32_t> referencesOf(const HeldCell& cell, ESM::RefNum refnum);

        /// Stands every placement and the light of `refnum` in `cell` through `transform`, or
        /// through the content's own where it is null, and away where `away` says, restanding what
        /// stood. Whether `cell` holds any of it.
        bool standAt(HeldCell& cell, ESM::RefNum refnum, const osg::Matrixf* transform, bool away);

        /// Stands or drops `stood` as `wanted` says, counting it in `standing`.
        void restand(Stood& stood, bool wanted, std::uint32_t& standing);

        /// Stands or drops every placement of `reference` the size rule shows, by what the game says of it now.
        void restand(HeldCell& cell, const HeldReference& reference);

        /// Puts `stood` in the top level under the ring's name and counts it in `standing`, and
        /// takes it out again. Dropping what does not stand is nothing.
        void stand(Stood& stood, std::uint32_t& standing);
        void drop(Stood& stood, std::uint32_t& standing);

        SceneDesc& mScene;

        float mMinSize = 0.0f;

        /// What the game says of the references, the grounds' adoption and the asks by distance.
        ReferenceWord mWord;
        GroundAdopter mGrounds;
        RingAsks mAsks;

        /// What the eye resolved at the last `place`, which every cell asked by.
        Sight mSight{};

        /// Where the eye looked from at the last `place`, which every billboard the ring stands turns to.
        std::optional<ViewBasis> mEye;

        std::uint32_t mPlaced = 0;
        std::uint32_t mGroundPlaced = 0;
        std::uint32_t mGrassPlaced = 0;

        /// The cells held, by cell, each in a row that keeps its place and the room a cell let go of grew.
        CellRows<HeldCell> mCells;

        /// The cells' groundcover held, the same way.
        CellRows<HeldGrass> mGrass;
    };

    template <class Held, class Keep, class LetGo>
    std::size_t CellPlacer::dropHeldUnless(CellRows<Held>& held, Keep keep, LetGo letGo)
    {
        return held.letGoUnless(keep, [&](Held& row) {
            dropSlots(row);
            mAsks.unaskAll(row);
            letGo(row);
            if constexpr (std::is_same_v<Held, HeldCell>)
                dropGround(row);
        });
    }
}
