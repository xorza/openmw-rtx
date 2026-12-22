#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include <osg/Matrixd>
#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec3d>
#include <osg/Vec3f>

#include <components/esm3/refnum.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/common/scratch.hpp>
#include <components/rtx/common/slots.hpp>
#include <components/rtx/common/steadymap.hpp>
#include <components/rtx/mirror/sceneadopter.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/worldtransform.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/terrain/pagedcellref.hpp>

namespace osg
{
    class Drawable;
    class StateSet;
}

namespace Rtx
{
    /// One thing the ring may stand in the top level: what it is, where, and the slot it holds
    /// while it stands. The one shape a static and a cell's ground share, so one call stands
    /// either and one call drops it.
    struct Stood
    {
        MeshIndex mMesh = sNoRow;
        MaterialIndex mMaterial = sNoRow;
        WorldTransform mTransform;

        /// Whether it is the model of a lamp that gives light, which the bounce takes no glow from
        /// (`MeshInstance::mLampBody`).
        bool mLampBody = false;

        /// Whether it shows the face wound clockwise (`MeshInstance::mClockwise`).
        bool mClockwise = false;

        /// What it is in every run of the same content (`MeshInstance::mKey`): its reference and part, or its
        /// cell for a ground.
        std::uint32_t mKey = 0;

        /// The slot it stands in, or none while the size rule, a script or the ring keeps it out.
        PlacementIndex mSlot = sNoRow;

        bool isStanding() const { return mSlot != sNoRow; }
    };

    /// What the game says of one reference the ring holds, which the content files cannot: one a reference
    /// (`HeldReference::mState`), so its every placement and its lamp's light hear one word —
    /// `ReferenceWord::standsBy`.
    struct ReferenceState
    {
        ESM::RefNum mRefNum;

        /// The gate the game decides its standing by, or `Terrain::sNoGate` — `CellPlacer::setGate`.
        std::uint32_t mGate = Terrain::sNoGate;

        /// A script has disabled the reference. Set as the cell is adopted and flipped by
        /// `CellPlacer::setReferenceEnabled`, which is what keeps it off the walk every frame makes.
        /// Behind a gate that decided, the gate's answer stands in for it.
        bool mDisabled = false;

        /// The game deleted the reference: nothing of it stands, whatever a script or a gate says.
        bool mBlacklisted = false;

        /// The game moved the reference out of the cell the content stands it in. The cell it
        /// stands in now is the game's to show once loaded, and the ring holds it in no other.
        bool mAway = false;
    };

    /// **One reference a held cell holds, and everything said of it once**: what the game says, what the size rule
    /// reads, its model, where the content stands it, its placements and its lamp. A row a reference where a
    /// placement of each of its parts once carried a copy, 136 bytes a part and an index entry beside it, written
    /// one by one whenever the game spoke.
    struct HeldReference
    {
        ReferenceState mState;

        /// What the size rule reads. A cell's references are held largest first, as the reader sorted them, so what
        /// the rule admits at any threshold is a prefix of its placements — `HeldCell::mShown`.
        float mRadius = 0.0f;

        /// Its model, held by the cell's models (`HeldCell::mModels`) for as long as the cell is, or null for a lamp
        /// with no model the ring stands.
        const PreparedModel* mModel = nullptr;

        /// Its placements, a run of `HeldCell::mPlacements`: a part each, less the parts the walk refused.
        std::uint32_t mFirst = 0;
        std::uint16_t mCount = 0;

        /// Where the content places it (`PreparedRef::mTransform`): what its placements and its lamp stand back at
        /// once the game forgets where it moved the reference.
        osg::Matrixf mContent{};

        /// Its lamp's light among `HeldCell::mLights`, or nothing where it gives none.
        std::optional<std::uint32_t> mLight{};
    };

    static_assert(sizeof(HeldReference) == 112, "a reference's row grew: one stands for every reference a ring holds");

    /// One placement the ring may stand: a part of a model at a reference. Its model, its part and what the game
    /// says of it are its reference's (`HeldCell::referenceOf`, `partOf`).
    struct Placement
    {
        Stood mStood;

        /// Which of the cell's references it is a part of (`HeldCell::mReferences`).
        std::uint32_t mReference = 0;

        /// Which part of the reference's model it places (`PreparedModel::mParts`): the template's drawable a game's
        /// ray meets in the part's place where no loaded cell holds it (`CellStreamer::heldCellAt`).
        std::uint16_t mPart = 0;

        /// The modes its part is shown in — `PreparedPart::mModes`.
        NightDayModes mModes;
    };

    static_assert(
        sizeof(Placement) == 96, "a placement grew: tens of thousands stand a cell ring, held for the flight");

    /// One part of a plant the ring may stand. No reference's word reaches it: no script names a reference of a
    /// groundcover file, and the game moves none.
    struct GrassPlacement
    {
        Stood mStood;

        /// The modes its part is shown in — `PreparedPart::mModes`.
        NightDayModes mModes;
    };

    /// A placement whose part stands under a billboard (`PreparedPart::mTurns`), which `CellPlacer::place` turns to the
    /// eye on every walk: its slot in its cell's placements, the model and the part its transform is made again from
    /// (`CellPlacer::standingOf`), and where its reference stands now, the content's place or where the game moved it,
    /// which the turn is made under.
    struct TurnedPlacement
    {
        std::uint32_t mAt = 0;
        const PreparedModel* mModel = nullptr;
        const PreparedPart* mPart = nullptr;
        osg::Matrixf mReference;
    };

    /// One lamp's light the ring may stand: what `CellPlacer::place` builds a light from on every
    /// walk, and what the game says of the lamp.
    struct HeldLight
    {
        /// Stands the light where `place` stands its reference: the content's transform, or the game's where it
        /// moved the lamp.
        void standAt(const osg::Matrixf& place)
        {
            mPosition = Misc::WorldPosition(osg::Vec3d(mAnchor) * osg::Matrixd(place));
            mScale = placedScale(place);
        }

        /// Where the light stands now, in the world. Composed in doubles, and narrowed about the scene's origin on
        /// each walk.
        Misc::WorldPosition mPosition{};

        /// How large its reference stands now, which `mGlowRadius` stands in the world by.
        float mScale = 1.0f;

        /// Where the model attaches the light in its own space (`PreparedLight::mAnchor`).
        osg::Vec3f mAnchor;

        SceneUtil::LightCommon mRecord;

        /// Which of the cell's references it is the lamp of (`HeldCell::mReferences`): whose word it stands by, and
        /// whose content place it stands back at.
        std::uint32_t mReference = 0;

        /// `PreparedLight::mBodiless`.
        bool mBodiless = false;

        /// `PreparedLight::mGlowRadius`.
        std::optional<float> mGlowRadius = std::nullopt;
    };

    /// **What a held cell asks of one material it holds**: the finest footprint its placements wearing the material
    /// lay before any distance, `0.5 log2(UvDensity / scale²)` at its least (`footprintStep`), and the ask it last
    /// made by its distance, or none yet. One a material a cell, so a band crossing re-asks each material once
    /// (`CellPlacer::askByDistance`).
    struct RingAsk
    {
        MaterialIndex mMaterial = sNoRow;
        float mFootprint = 0.0f;
        MaterialAsk mAsk{};
    };

    /// A cell's ground as the frame holds it: its rows and where it stands. Its own type, because they are empty
    /// together. How many layers it has and whether it is flattened are its material row's, which is read and not
    /// copied, and its textures are that row's layers', which the texture table holds.
    struct HeldGround
    {
        /// Whether the land stands anything, and so whether the rows below name anything.
        bool mStands = false;

        /// The rows the ring stands, which no drawable and no state set will ever name, at the
        /// cell's centre, which the mesh's own positions are relative to.
        Stood mStood;

        /// The ring's holds on those rows, which `CellPlacer::dropGround` gives back.
        MeshHold mMeshHold;
        MaterialHold mMaterialHold;

        /// Empties it for the next cell.
        void reuse() { reuseKeeping(*this); }
    };

    /// A cell the frame has adopted. Its vectors are kept when it is dropped, so a cell that arrives
    /// later refills them rather than growing new ones — `Recycled`.
    struct HeldCell
    {
        osg::Vec2i mCell;

        /// What it asks of each material it holds, by material (`RingAsk`), and how far its placements reach past
        /// its square, its largest radius: what its distance is measured short by, so no placement is nearer than
        /// it says. The distance it last asked at, in whole cells of the band, or nothing before its first.
        std::vector<RingAsk> mAsks;
        float mReachOut = 0.0f;
        std::optional<float> mAskedAt{};

        /// Its references, largest radius first as the reader sorted them, and behind them the lamps that have no
        /// model the ring stands.
        std::vector<HeldReference> mReferences;

        /// Its references' placements, each reference's a run (`HeldReference::mFirst`), so largest radius first too.
        std::vector<Placement> mPlacements;

        /// Its placements that turn to the eye, by their slot ascending.
        std::vector<TurnedPlacement> mTurned;

        /// How many of `mPlacements` the size rule admitted on the last `CellPlacer::place`: every
        /// placement before this stands unless a script disabled it, and none after it does. What a
        /// walk touches is the two ends of this and not the vector. Written by `show` alone.
        std::size_t mShown = 0;

        /// **The two radii, squared, the size rule's threshold stood between when it admitted `mShown`**: the last
        /// placement shown's, and the first hidden's. While the threshold squared stays in `(mHiddenAt, mShownAt]`
        /// the rule admits what it admitted, so a walk reads these two and searches nothing, where it searched
        /// every held cell's placements through their references on every frame, 0.2 ms of one at a reach of
        /// thirty cells. Infinite where there is no such placement.
        float mShownAt = std::numeric_limits<float>::infinity();
        float mHiddenAt = -std::numeric_limits<float>::infinity();

        std::vector<PreparedModel*> mModels;

        /// The ground, which stands nothing where the land names none.
        HeldGround mGround;

        /// The cell's lamps, which `CellPlacer::place` stands on every walk at the frame's own hour.
        std::vector<HeldLight> mLights;

        /// Its references by their number, so what the game says of one reference reaches that reference and not
        /// every row of every cell held: indices into `mReferences`, one a reference.
        std::vector<std::uint32_t> mByRefNum;

        /// Its gated references by their gate, so a gate's word reaches the few behind it: a story's step tells a
        /// thousand gates on one frame, which each walked every placement of every cell held.
        std::vector<std::uint32_t> mByGate;

        const HeldReference& referenceOf(const Placement& placement) const { return mReferences[placement.mReference]; }

        /// Says the size rule admits the first `shown` placements, and between which two radii it does.
        void show(const std::size_t shown)
        {
            assert(shown <= mPlacements.size());
            const auto radiusSquaredAt = [&](const std::size_t at) {
                const float radius = referenceOf(mPlacements[at]).mRadius;
                return radius * radius;
            };
            mShown = shown;
            mShownAt = shown > 0 ? radiusSquaredAt(shown - 1) : std::numeric_limits<float>::infinity();
            mHiddenAt = shown < mPlacements.size() ? radiusSquaredAt(shown) : -std::numeric_limits<float>::infinity();
        }

        /// The part of its reference's model `placement` places.
        const PreparedPart& partOf(const Placement& placement) const
        {
            return referenceOf(placement).mModel->mParts[placement.mPart];
        }

        /// Empties it for the next cell, keeping the room every list grew.
        void reuse()
        {
            // Nothing may stand: a spare that still stood would stand twice on the next adopt.
            // `CellPlacer::dropSlots` is what every caller runs first.
            assert(std::none_of(mPlacements.begin(), mPlacements.end(),
                       [](const Placement& placement) { return placement.mStood.isStanding(); })
                && !mGround.mStood.isStanding() && "a cell reused with something still standing");

            assert(std::none_of(mAsks.begin(), mAsks.end(), [](const RingAsk& ask) { return !ask.mAsk.empty(); })
                && "a cell reused with its asks still standing");
            reuseKeeping(*this, &HeldCell::mReferences, &HeldCell::mPlacements, &HeldCell::mTurned, &HeldCell::mModels,
                &HeldCell::mLights, &HeldCell::mByRefNum, &HeldCell::mByGate, &HeldCell::mGround, &HeldCell::mAsks);
        }
    };

    /// A cell's groundcover the frame has adopted: a placement a part of a plant, stood all
    /// together while the cell is within the groundcover's reach and dropped all together past it.
    /// No size rule, no gate and no script: a plant is small everywhere, and no script names a
    /// reference of a groundcover file. Its vectors are kept when it is dropped, as a cell's are.
    struct HeldGrass
    {
        osg::Vec2i mCell;

        std::vector<GrassPlacement> mPlacements;

        /// Its placements that turn to the eye, by their slot ascending.
        std::vector<TurnedPlacement> mTurned;

        /// The materials its placements wear, each once, which it asks at the finest footprint for as long as it is
        /// held: a plant stands within the groundcover's reach, which is near.
        std::vector<MaterialAsk> mAsked;

        std::vector<PreparedModel*> mModels;

        /// Whether `mPlacements` stand, which `CellPlacer::place` decides on every walk.
        bool mShown = false;

        /// Empties it for the next cell, keeping the room every list grew.
        void reuse()
        {
            assert(std::none_of(mPlacements.begin(), mPlacements.end(), [](const GrassPlacement& placement) {
                return placement.mStood.isStanding();
            }) && "a cell's grass reused with something still standing");

            assert(mAsked.empty() && "a cell's grass reused with its asks still standing");
            reuseKeeping(*this, &HeldGrass::mPlacements, &HeldGrass::mTurned, &HeldGrass::mModels, &HeldGrass::mAsked);
        }
    };

    /// What the frame holds of the models and the images the reader lent it, and what it adopted
    /// them as — the bookkeeping half of the cell ring. The count here is the frame's, and the
    /// reader keeps one of its own, because it lends to cells the frame has not seen yet.
    class CellHolds
    {
    public:
        /// One part of a model as the scene holds it, and what it was adopted under — kept here
        /// rather than read off the model at release, because a world that is detached lets go of
        /// its models before the walk that could release them runs. Raw, because the identity maps
        /// own both for as long as the holds stand.
        struct AdoptedPart
        {
            MeshIndex mMesh = sNoRow;
            MaterialIndex mMaterial = sNoRow;

            const osg::Drawable* mDrawable = nullptr;
            const osg::StateSet* mKey = nullptr;
        };

        /// A model the frame knows of: named by a cell it holds or by one the reader has handed
        /// over and it has not adopted. The frame forgets a model when no cell of either kind
        /// names it.
        struct HeldModel
        {
            PreparedModel* mModel = nullptr;

            /// Empty until the first cell naming the model is adopted.
            std::vector<AdoptedPart> mParts;

            /// Cells that name it, adopted or handed over and waiting.
            std::uint32_t mNamed = 0;

            /// Empties it for the next model, keeping the room its parts grew.
            void reuse() { reuseKeeping(*this, &HeldModel::mParts); }
        };

        /// Room for every model a ring of cells names, made once.
        CellHolds();

        /// The entry for `model`, made where the frame knows of none. Good until the next model
        /// the frame learns of, which may move every entry.
        HeldModel& know(PreparedModel& model);

        /// The entry for a model the frame knows of.
        HeldModel& knownOf(const PreparedModel& model);

        /// Adopts a model's parts into the scene, where a cell first stands it. One hold per part on
        /// the mesh and on the material, which `release` gives back.
        void adoptParts(HeldModel& held, SceneAdopter& into);

        /// Counts one cell of `model` off, and forgets the model where none is left: its parts'
        /// holds go back on the next `releaseParts`.
        void release(PreparedModel& model);

        /// Gives the holds of every part `release` and `forget` let go of back to the walk,
        /// deferred because a release can happen outside one and only the walk can reach the
        /// resolvers. Run at both ends of a walk.
        void releaseParts(SceneAdopter& into);

        /// Lets go of every model, keeping their parts' holds for `releaseParts`. What the reader
        /// lent dies with it, so nothing is given back here.
        void forget();

        /// `Kept::getPastRoom`, of the models.
        std::uint32_t getPastRoom() const { return mPastRoom; }

    private:
        /// By the model, unordered: a sorted run of rows that each own a vector moved every row
        /// after a new model, on the frame a cell lands. Reserved at the budget, so no landing
        /// rehashes it; only `forget` walks it, and in no order it needs.
        SteadyMap<const PreparedModel*, HeldModel> mModels;
        std::uint32_t mPastRoom = 0;

        /// A model's row taken back out is room the next one refills rather than a heap call on
        /// the frame a cell lands.
        Recycled<HeldModel> mSpareModels;

        /// Parts let go of and not yet released to the walk. See `releaseParts`.
        std::vector<AdoptedPart> mReleasing;
    };
}
