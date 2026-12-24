#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Vec2f>
#include <osg/Vec2i>
#include <osg/Vec3f>

#include <components/esm3/refnum.hpp>
#include <components/rtx/common/stepped.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/image/specularlayout.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>
#include <components/rtx/mirror/cells/read/readermemory.hpp>
#include <components/rtx/mirror/cells/supply/cellsupply.hpp>
#include <components/rtx/mirror/sceneadopter.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/terrain/pagedcellref.hpp>

#include "adoptionbacklog.hpp"
#include "cellholds.hpp"
#include "cellplacer.hpp"
#include "heldcell.hpp"
#include "heldgrass.hpp"
#include "materialsahead.hpp"
#include "predictedbands.hpp"
#include "worldaround.hpp"

namespace Rtx
{
    /// The world's cells as this renderer stands them: their ground off the land records, and the statics of the cells
    /// the simulation does not hold as instances of their templates. Not `Terrain::QuadTreeWorld`'s chunks nor
    /// `Terrain::ObjectPaging`'s merges, which cut and fold geometry by the eye's distance on the frame that first
    /// meets it: two thirds of the tail a cell ring costs. A ray tracer has no draw calls to save: a top level takes a
    /// thousand instances of one bottom level as one entry apiece, and a cell's own 65 × 65 grid meets its neighbours
    /// vertex for vertex.
    ///
    /// Two rings, and a thread between them. The *prepared* ring is the reach plus one band: each cell in it has been
    /// read by the thread and adopted by the frame into the scene, so its meshes stand on the device before anything
    /// can see them, and is kept until it is a cell past the band (`keptTo`). The *placed* ring is the reach: a cell in
    /// it has its ground in the top level, and outside the active grid its statics too. A frame adopts at most one
    /// prepared cell and moves the placements of the cells that crossed a boundary. This is the policy; `CellHolds` is
    /// the bookkeeping of what the reader lent and the holds adoption took; `CellPlacer` is what stands and by what
    /// rule. A model's drawable is the template's, so a mesh adopted here is the mesh the frame's walk finds under the
    /// clone when the cell becomes active, and nothing is uploaded twice. The ground's rows are the ring's own: no
    /// drawable will ever name them, so the placer holds them on the scene. What this adopts goes through the
    /// extractor's own resolvers inside the walk (`SceneAdopter`), and holds by `Reach::mHolds`. Everything the thread
    /// reads is lent and given back; `Spares` says why an address and not a shared count.
    ///
    /// **The lamps of the cells the game has not loaded are the ring's too.** `REC_LIGH` is not a paged type and must
    /// not become one, because both renderers read the paging's type filter; rays go everywhere, and a town four cells
    /// away that goes dark at dusk is the world stating something the content files do not. Read with the cell's other
    /// records in one walk, off the frame: the light stood by `CellPlacer::place`, and the model as any static's.
    class CellStreamer
    {
    public:
        /// @param adopter what every row this stands is adopted through, and the scene it stands
        ///        them in — the extractor whose world walk collects this.
        explicit CellStreamer(SceneAdopter& adopter);

        CellStreamer(const CellStreamer&) = delete;
        CellStreamer& operator=(const CellStreamer&) = delete;

        /// Stops the thread. A cell in flight is finished and dropped rather than waited out.
        ~CellStreamer();

        /// **Stops the reader with nothing of the scene touched**: what a world detached while an exception unwinds
        /// does, where the scene is whatever the throw left and every drop's assert would stand between the throw
        /// and its message. The reader's thread reads the storages the world owns, so it is joined all the same.
        /// What the frame held stays held, and goes with the scene; the ring follows no world after it.
        void stop();

        /// Where the world is now, and what of it is read. A world with no content stands nothing,
        /// and a change of what is read drops everything held and starts again. A change of the
        /// day-night mode moves the switches of every cell held at once —
        /// `CellPlacer::setNightDay`. Told once a frame, before the walk.
        void follow(const WorldAround& around);

        void setMinSize(float minSize) { mPlacer.setMinSize(minSize); }

        /// Whether a walk waits for the cell it is about to adopt, so which frame a cell is adopted on is the
        /// schedule's answer and not the thread's. **The order is the frame's**: a walk adopts the nearest cell it
        /// wants by the rule `ask` sorts by, and waits for it where the reader has not handed it over yet. Not the
        /// reader's order, which a newer ask breaks off at a cell the wall decides: two runs adopted two cells in two
        /// orders, and stood the same ground in other slots. One cell and one cell's groundcover a frame either way.
        void setSettled(bool settled);
        bool isSettled() const { return mSettled; }

        /// How many cells of its band the ring still has to stand after the last walk, and how many
        /// cells' groundcover of the grass band: asked for and not yet read, or read and waiting for
        /// the frame that adopts them. What a harness stop waits out before it measures, settled or
        /// not.
        std::uint32_t getCellsToStand() const;

        /// How many cells of the band the last walk may have left unheld by the rule of one cell a frame alone
        /// (`AdoptionBacklog`): what a check holds the ground's cells against on a stop that flies.
        std::uint32_t getAdoptionBacklog() const { return mBacklog.get(); }

        /// How many cells of the drawn reach held at `through` or above the last walk left unheld: what a frame shows
        /// the world without, which the world's wait under the loading screen waits out
        /// (`MWRender::RtxRenderer::standWhole`), the active grid's alone at `HoldTier::Near` and the whole reach at
        /// `HoldTier::Shown`. The band past the reach streams on behind it, hidden.
        std::uint32_t getCellsToShow(HoldTier through) const;

        /// **How far the eye moves over the ground before the bands follow it**, a share of a cell. A retarget is the
        /// table's whole band relaxed and sorted under the monitor the reader files through, and on every frame of a
        /// moving eye it was half the ring's walk at a reach of thirty cells
        /// (`docs/research/2026-12-01-ring-retarget.md`). An eighth leaves seven eighths of the cell a band reads
        /// ahead of the reach, and a height is no move: a head's bob retargeted too.
        static constexpr float sFollowShare = 0.125f;

        /// Whether the last walk asked the reader for a band, which a walk outdoors with a reader does and one indoors
        /// or with no world to read does not: a count of cells to show is nought for want of an ask as well as for a
        /// band that stands.
        bool asks() const { return mAsked.has_value(); }

        /// `CellSupply::awaitFiledFor`: what a frame under a loading screen waits on between two walks that adopted
        /// nothing.
        bool awaitFiledFor(std::chrono::milliseconds patience) { return mSupply.awaitFiledFor(patience); }

        /// Whether a cell under the square from `low` to `high`, world units on the plane, is in the
        /// band the last walk asked over and not yet held: a picture of the ground there taken now
        /// shows the cell's objects on nothing. False where the last walk stood nothing.
        bool waitsUnder(const osg::Vec2f& low, const osg::Vec2f& high) const;

        /// Where the game predicts the eye will stand, which the preload worker writes as it preloads and the walk
        /// stands a band hidden around (`MWRender::TracedTerrain::createView`). Its lock is its own.
        PredictedBands& getPredictedBands() { return mPredictedBands; }

        /// What the game's preloader tells of the models it loaded, whose materials a walk holds ahead of the cell
        /// that wears them (`MaterialsAhead`): `read` from the preload worker. It reads under the world `follow` is
        /// told, and keeps what it holds through a reader made again, which lent it nothing: the rooms behind a
        /// door are another worldspace, and their models were told from this one.
        MaterialsAhead& getAhead() { return mAhead; }

        /// `CellSupply::getReaderMemory`.
        ReaderMemory getReaderMemory() { return mSupply.getReaderMemory(); }

        /// `SceneExtractor::countPastRoom`, of the models the ring holds.
        std::uint32_t countPastRoom() const { return mHolds.getPastRoom(); }

        /// `CellPlacer::setReferenceEnabled`, `blacklistReference`, `moveReference` and
        /// `forgetReferences`, over the cells held. Between frames, which the ring's own turn
        /// asserts: a reference changed between `follow` and the end of `collect` would land on
        /// cells the frame is placing.
        void setReferenceEnabled(ESM::RefNum refnum, bool enabled);
        void blacklistReference(ESM::RefNum refnum);
        void moveReference(ESM::RefNum refnum, const ReferencePlace& place, ReferenceStands stands);
        void forgetReferences();

        /// `CellPlacer::setGate`, over the cells held, between frames as the three above are.
        void setGate(std::uint32_t gate, Terrain::GateState state);

        /// Hands the adopter everything held that the graph does not parent, and adds what it stood
        /// to the walk's counts, because the ring is stood inside the adopter's walk — the one of
        /// `frame`, so a frame walked twice adopts one cell and not two — with every billboard it stands turned to
        /// `eye`, the walk's own (`WalkTold::mEye`).
        void collect(std::size_t frame, const std::optional<ViewBasis>& eye);

        /// Whether this ring adopts through `adopter`, which is what a walk that collects it is.
        bool adoptsThrough(const SceneAdopter& adopter) const { return &mAdopter == &adopter; }

        /// Gives the adopter back every hold `forget` let go of, for a ring the frame will not walk
        /// again — a world detached. `collect` does the same at both ends of a walk. **And everything held ahead**,
        /// which no reader lent and `forget` leaves standing.
        void releaseHolds()
        {
            mHolds.releaseParts(mAdopter);
            mAhead.forget(mAdopter.getScene());
            mAhead.release(mAdopter);
        }

        /// Appends the reference number of every static standing in the top level, for a check
        /// that asks the game whether it stands the same one.
        void collectStanding(std::vector<ESM::RefNum>& into) const;

        /// Appends what every gate that decided says of each reference behind it in a cell of the
        /// active grid, for a check that asks the game whether its own scripts left each the same
        /// way — `CellPlacer::collectGateVerdicts`.
        void collectGateVerdicts(std::vector<GateVerdict>& into) const;

        // Read by the tests and by nothing else.
        /// How many cells the prepared ring holds.
        std::size_t getHeldCellCount() const { return mPlacer.getHeldCount(); }

        /// How many cells' groundcover the ring holds.
        std::size_t getHeldGrassCount() const { return mPlacer.getGrassHeldCount(); }

        /// Whether the ground of the cell at `cell` stands in the top level, which is whether the
        /// trace draws it — `CellPlacer::standsGround`.
        bool standsGround(const osg::Vec2i& cell) const { return mPlacer.standsGround(cell); }

        /// `CellPlacer::getGroundTier`.
        HoldTier getGroundTier(const osg::Vec2i& cell) const { return mPlacer.getGroundTier(cell); }

        /// The cell held at `cell`, or null: its placements, standing or not, which a game's ray meets where the trace
        /// draws them, each with its reference's number and its part's drawable (`HeldCell::referenceOf`, `partOf`).
        /// Valid until the next walk.
        const HeldCell* heldCellAt(const osg::Vec2i& cell) const { return mPlacer.heldCellAt(cell); }

        /// What the held cells hold against what stands, by each cell's distance from the eye's cell as the last
        /// `follow` said it (`CellPlacer::countStanding`).
        RingStanding countStanding() const { return mPlacer.countStanding(mAround.mWorld.mGrid.cellOf(mAround.mEye)); }

    private:
        /// Counts one more cell naming each of `models`, so the frame knows of every model a cell
        /// it may adopt names.
        void know(std::span<PreparedModel* const> models);

        /// What adopting a cell and a cell's grass share: the reader's refusals and its figures
        /// taken, and the parts of each of the prepared's models the frame has not adopted yet.
        template <class Prepared>
        void adoptModels(Prepared& prepared);

        /// Moves the table's bands to `target`, lets go of the cells past what they keep, holds each held ground at its
        /// band's tier, and counts the eye's band's cells against what the placer holds.
        void retarget(const CellTarget& target);

        /// The tier a cell's ground is held at under the last target: `Shown` in the drawn reach, `Hidden` in a band
        /// past it, the eye's or a predicted one, `Kept` past every band.
        HoldTier tierOf(const osg::Vec2i& cell) const;

        /// Forgets the target with the band's counts made from it, for a walk that stands nothing:
        /// indoors, or with no reader.
        void standNothing();

        /// How far out a cell asked for within `band` is kept: one cell past it, nought for a band of
        /// nought. A cell is read at the band and, once adopted, let go a cell further out, so an eye
        /// that walks to and fro across the band's edge reads no cell again that it stood — a load range
        /// and a wider unload range, as every open-world streamer keeps. A read not yet adopted goes back
        /// where its band leaves it (`CellTable::retarget`). What stands is the reach whatever is held.
        float keptTo(float band) const;

        /// Whether the table, asked `asked`, still serves `target`: the same bands and grid, and the eye and each
        /// predicted centre within `sFollowShare` of a cell of where it was asked from.
        static bool serves(const CellTarget& asked, const CellTarget& target);

        /// How many cells of the band the last target walked the ring holds, and the grass's, counted
        /// off the cells: what the two counts `retarget` and `adopt` keep must equal, which the walk
        /// asserts.
        std::uint32_t countHeldInBand() const;
        std::uint32_t countGrassHeldInBand() const;

        /// Counts the models of every read the table filed since the last walk, and adopts the nearest cell and the
        /// nearest cell's grass read, one of each and `frame`'s worth.
        void adoptRead(std::size_t frame);

        void adopt(PreparedCell& cell);
        void adopt(PreparedGrass& grass);

        /// The grass disc's radius: the groundcover's reach and the prepared band past it, nought
        /// where the world has no groundcover.
        float grassBand() const;

        /// What a cell the ring lets go of owes: its hold on each model, and the reader's holds on its models, handed
        /// to the supply. A cell's grass owes the same, and so does a cell read and never adopted. A hold is a
        /// cell's, which is what makes a return exact whatever the thread read in between.
        void letGo(std::span<PreparedModel* const> models);

        /// The whole of what a walk does to the rings: what `collect` wraps in the walk it is inside.
        void walkRings(ExtractionStats& stats, std::size_t frame, const std::optional<ViewBasis>& eye);

        /// Lets go of every cell, every model and every image the frame holds. What the supply lent
        /// dies with its reader, so this runs before the supply is pointed anywhere else.
        void forget();

        SceneAdopter& mAdopter;

        /// The cells themselves, read on a thread of its own.
        CellSupply mSupply;

        /// The models and images lent, and what they were adopted as.
        CellHolds mHolds;

        /// The cells held, and what of them stands by what rule.
        CellPlacer mPlacer;

        /// Where the eye is and how much world there is around it, as the last `follow` said.
        WorldAround mAround;

        /// Where the ring stands in a frame: told where the world is, or walked. `follow` comes
        /// before `collect` — "told once a frame, before the walk" — and a walk that was not told
        /// is asserted where it happens rather than standing last frame's rings.
        enum class Turn
        {
            Followed,
            Collected,
        };

        Stepped<Turn> mTurn{ Turn::Collected };

        bool mSettled = false;

        /// Whether `stop` ended it, its holds left as the throw left them.
        bool mStopped = false;

        /// What the table was last retargeted to, which a walk retargets it from only where the bands, a prediction
        /// or the active grid moved, or the eye moved `sFollowShare` of a cell over the ground. The walk's own.
        std::optional<CellTarget> mAsked;

        /// Every centre the game predicts, refilled a frame, of which the target keeps the nearest.
        std::vector<osg::Vec3f> mPredictedCentres;

        PredictedBands mPredictedBands;
        MaterialsAhead mAhead;

        /// How many cells the band held when `retarget` last walked it, the reach and the band past it,
        /// or nought where the last walk stood nothing — indoors, or with no reader. The grass band's
        /// the same way.
        std::uint32_t mBandCells = 0;
        std::uint32_t mGrassBandCells = 0;

        /// How many of those the ring holds: counted where `retarget` walks the band, and one more for
        /// each cell adopted inside it after. Not the held count, which takes in the cells kept past
        /// the band (`keptTo`), so what is left to stand is the band's cells less these.
        std::uint32_t mBandHeld = 0;
        std::uint32_t mGrassBandHeld = 0;

        /// The frame a cell, and a cell's grass, was last adopted on, so a frame walked twice
        /// adopts once.
        std::size_t mAdoptedFrame = ~std::size_t{ 0 };
        std::size_t mGrassAdoptedFrame = ~std::size_t{ 0 };

        /// What the rule of one cell a frame leaves the band lacking.
        AdoptionBacklog mBacklog;

        // Refilled per walk.
        CellsDropped mDropped;
        std::vector<PreparedCell*> mFiledScratch;
        std::vector<PreparedGrass*> mFiledGrassScratch;
    };
}
