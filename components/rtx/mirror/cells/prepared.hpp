#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include <osg/Drawable>
#include <osg/Image>
#include <osg/Matrixf>
#include <osg/Node>
#include <osg/StateSet>
#include <osg/Vec2f>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <components/esm3/refnum.hpp>
#include <components/misc/convert.hpp>
#include <components/rtx/common/letgo.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/common/scratch.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/mirror/flipbook.hpp>
#include <components/rtx/mirror/materialresolver.hpp>
#include <components/rtx/mirror/meshreader.hpp>
#include <components/rtx/preprocess/contentstats.hpp>
#include <components/rtx/scene/foldedshape.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/packedstreams.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/uvdensity.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/terrain/pagedcellref.hpp>
#include <components/vfs/pathutil.hpp>

#include "nightday.hpp"

namespace NifOsg
{
    class AutoTransform;
}

namespace Rtx
{
    /// Where a moved reference stands against the cell its content placed it in: there, or away in another, which the
    /// game shows once that cell is loaded (`CellPlacer::moveReference`).
    enum class ReferenceStands : std::uint8_t
    {
        InItsCell,
        Away,
    };

    /// Where a reference stands, as the content places it or the game holds it now: what a clone's
    /// transform is composed of (`transformOf`).
    struct ReferencePlace
    {
        osg::Vec3f mPosition;

        /// About x, y and z, in radians, as `ESM::Position::rot` holds it.
        osg::Vec3f mRotation;

        float mScale = 1.0f;
    };

    /// The reference's own space to the world's, composed as the game composes the transform it
    /// stands a clone under: translated, rotated, then scaled.
    inline osg::Matrixf transformOf(const ReferencePlace& place)
    {
        const float rotation[3] = { place.mRotation.x(), place.mRotation.y(), place.mRotation.z() };

        osg::Matrixf transform;
        transform.preMultTranslate(place.mPosition);
        transform.preMultRotate(Misc::Convert::makeOsgQuat(rotation));
        transform.preMultScale(osg::Vec3f(place.mScale, place.mScale, place.mScale));
        return transform;
    }

    /// One ground texture a cell's land names, and the weights that place it.
    struct PreparedLayer
    {
        /// The tiling ground texture: the path the land names it by, and its image, opened on the reader's thread
        /// or null where the file does not read — a layer the texture table stands in for. **Held by the layer
        /// and no longer than the cell is lent**: the texture table's row holds the image from the adoption on, and
        /// the image manager's cache answers one object a file for as long as either does, where a reading lent a
        /// cell and given back by the frame was a fourth stream of returns for the same hold.
        VFS::Path::Normalized mPath;
        osg::ref_ptr<const osg::Image> mImage;

        /// The same for the layer's normal map as the storage found it beside the diffuse (`_nh`
        /// before `_n`): an empty path and no image where there is none.
        VFS::Path::Normalized mNormalPath;
        osg::ref_ptr<const osg::Image> mNormalImage;

        /// Whether the land asks that map for a height, which it carries only where its format has room for one
        /// (`carriesHeight`).
        bool mParallax = false;

        /// Where that normal map's alpha is a height — an `_nh` the storage found, and `carriesHeight` —
        /// the heights it spans (`alphaRange`), and nothing where it is no height.
        std::optional<AlphaRange> mRelief{};

        /// Whether the storage swapped `_diffusespec` in for the diffuse. What its alpha means is
        /// the layout's to say, and the placer is what knows the layout.
        bool mDiffuseSpec = false;

        /// Into `PreparedGround::mWeights`. An empty run is a layer covering the whole cell.
        Run mWeights;

        /// The scene's row as far as the land record fills it — the grid and the two transforms —
        /// so adopting a layer copies one value and writes the two slots the scene hands out,
        /// `mDiffuse` and `mMaskOffset`. Starts as `wholeLayer`.
        MaterialLayer mRow = wholeLayer();
    };

    /// One cell's ground, read off the land records on a thread that is not the frame's. A cell
    /// and not a chunk: the content's own 65 × 65 grid shares its edge rows with its neighbours, so
    /// two cells meet vertex for vertex whatever the eye does.
    struct PreparedGround
    {
        /// False where the land names no ground at all, which stands nothing.
        bool mStands = false;

        /// The cell's centre in world units, which the positions are relative to.
        osg::Vec3f mOrigin;

        /// Packed as the scene takes them (`PackedMesh`), on the reader's thread.
        std::vector<osg::Vec3f> mPositions;
        std::vector<std::uint32_t> mNormals;

        /// The land's own per-vertex colour, in linear light — `VCLR`, painted over two thirds of
        /// Morrowind's exterior vertices. White for a cell with no land record.
        std::vector<Shaders::GpuVertexColour> mColours;

        /// The reader's own, shared by every cell of one shape: a grid's corners and its
        /// triangulation are the same for every cell.
        std::span<const osg::Vec2f> mTexCoords;
        std::span<const std::uint32_t> mIndices;

        osg::BoundingBoxf mBounds;
        UvDensity mUvDensity{};
        MeshKey mKey;

        /// What `mIndices` are filed under, the reader's own as they are: digested once a shape.
        MeshKey mSharedIndexKey;

        std::vector<PreparedLayer> mLayers;

        /// Every layer's weights end to end, row by row.
        std::vector<float> mWeights;

        /// Makes room for the next cell, keeping what the buffers grew.
        void reuse()
        {
            reuseKeeping(*this, &PreparedGround::mPositions, &PreparedGround::mNormals, &PreparedGround::mColours,
                &PreparedGround::mLayers, &PreparedGround::mWeights);
        }

        /// The ground as the scene takes it, its indices the run every cell of one shape shares; the key as made, or
        /// as `keyOf` makes it of this.
        PackedMesh mesh() const
        {
            return PackedMesh{ .mPositions = mPositions,
                .mNormals = mNormals,
                .mTexCoords = mTexCoords,
                .mColours = mColours,
                .mIndices = mIndices,
                .mSharedIndexKey = mSharedIndexKey,
                .mBounds = mBounds,
                .mUvDensity = mUvDensity,
                .mKey = mKey };
        }
    };

    /// A `NiBillboardNode` a part stands under, which the ring turns to the eye on every walk (`facingEye`), as the
    /// frame's walk turns the graph's: where its parent stands in the frame below the billboard over it, or in the
    /// template's for the outermost.
    struct PreparedTurn
    {
        /// The template's own, held by `PreparedModel::mTemplate`.
        const NifOsg::AutoTransform* mBillboard = nullptr;

        osg::Matrixf mAbove;
    };

    /// The billboards a part stands under, outermost first, into `PreparedModel::mTurns`, and where it stands below the
    /// innermost: what its place in the template is made of on every walk, where `PreparedPart::mLocal` holds it at the
    /// rotation the file was authored with.
    struct PartTurns
    {
        Run mTurns;
        osg::Matrixf mBelow;
    };

    /// One drawable of a prepared model: what the frame adopts it under, and where its triangles
    /// sit in the model's buffers.
    struct PreparedPart
    {
        /// The template's own drawable, which is the identity the frame's walk will find a clone's
        /// mesh under. Held, so the address stays true for as long as the reading does.
        osg::ref_ptr<const osg::Drawable> mDrawable;

        MaterialReading mMaterial;

        /// What the frame keys `mMaterial` on, into `PreparedModel::mChains`
        /// (`MaterialResolver::chainOf`).
        Run mChain;

        /// The maps of `mMaterial` the model's flipbooks turn, into `PreparedModel::mFlipped` (`flippedMaps`).
        Run mFlipped;

        /// Where the part stands in the template's own space.
        osg::Matrixf mLocal;

        /// Whether it shows the face wound clockwise (`clockwiseThrough`).
        bool mClockwise = false;

        /// Where this part's packed mesh sits in the model's streams, with its key, bounds and shape.
        PackedRuns mRuns;

        /// The modes the part is shown in: every branch of a `NightDaySwitch` is read, because
        /// which one the world shows is the frame's to say (`CellPlacer::setNightDay`).
        NightDayModes mModes;

        /// The billboards it stands under, or nothing where it stands still.
        std::optional<PartTurns> mTurns;
    };

    /// What a model is read as: a reference's, or groundcover's, with the alpha test upstream's groundcover states over
    /// every model it draws (`CellReader::readModel`).
    enum class ModelUse : std::uint8_t
    {
        Reference,
        Groundcover,
    };

    /// A model read whole on a thread that is not the frame's: its parts, the folded geometry of every one of them
    /// packed as the scene copies it, keyed and bounded, and the images they name. Owned by the reader and lent to
    /// every cell that names it, once per cell (`Lent` counts them); refilled for the next model once every hold is
    /// back. Flat, one buffer per attribute, because a cell names hundreds of models of a handful of parts each.
    struct PreparedModel : Lent
    {
        /// The corrected path the model was read under, which is what the reader finds it by
        /// beside `mUse`.
        std::string mPath;

        /// What it was read as.
        ModelUse mUse = ModelUse::Reference;

        /// Held, because every part's drawable and state set are the template's own.
        osg::ref_ptr<const osg::Node> mTemplate;

        /// The template's own bound, which is what the paging measured a reference by.
        float mRadius = 0.0f;

        /// Whether a part, in any branch of a day-night switch, gives light of its own
        /// (`SurfaceDescription::emits`), which exempts its references from the size rule.
        bool mEmits = false;

        /// **The most parts a model stands**, which a placement names its part by in sixteen bits and a reference
        /// counts its placements in (`Placement::mPart`, `HeldReference::mCount`): the walk leaves out what is past
        /// it and says so (`TemplateWalk`), since how many drawables a file holds is the content's to say.
        static constexpr std::size_t sPartsMost = std::numeric_limits<std::uint16_t>::max();

        std::vector<PreparedPart> mParts;

        /// Every part's packed mesh (`PreparedPart::mRuns`).
        PackedStreams mStreams;

        /// Every part's chain of the state sets that state anything, root first, one after another
        /// (`PreparedPart::mChain`). Not held: the template holds every one of its own, and the
        /// world's graph the one above them (`CellWorld::mAbove`).
        std::vector<const osg::StateSet*> mChains;

        /// Every part's maps a flipbook turns, one after another (`PreparedPart::mFlipped`): each frame list is a
        /// controller's of the template's.
        std::vector<FlippedMap> mFlipped;

        /// Every turned part's billboards, one after another (`PartTurns::mTurns`).
        std::vector<PreparedTurn> mTurns;

        /// Why its walk left a drawable of it out — the first one — or empty. The model stands
        /// without it, as the frame's walk stands one without a drawable it refuses.
        std::string mRefused;

        /// Gives its buffers' room back, where a preparation's thread is asked for it. Lent nowhere.
        void letGoBuffers()
        {
            letGoOf(mParts);
            mStreams.letGo();
            letGoOf(mChains);
            letGoOf(mFlipped);
            letGoOf(mTurns);
        }

        /// What one of its parts comes to, as the frame adopts it. The spans are into this model's
        /// own storage, and live for as long as it is lent.
        PackedMesh readingOf(const PreparedPart& part) const { return mStreams.of(part.mRuns); }

        /// What the frame keys one of its parts' material on, into this model's own storage.
        std::span<const osg::StateSet* const> chainOf(const PreparedPart& part) const
        {
            return part.mChain.in(std::span<const osg::StateSet* const>(mChains));
        }

        /// The maps of one of its parts' material the model's flipbooks turn, into this model's own storage.
        std::span<const FlippedMap> flippedOf(const PreparedPart& part) const
        {
            return part.mFlipped.in(std::span<const FlippedMap>(mFlipped));
        }

        /// The billboards one of its turned parts stands under, into this model's own storage.
        std::span<const PreparedTurn> turnsOf(const PartTurns& turns) const
        {
            return turns.mTurns.in(std::span<const PreparedTurn>(mTurns));
        }

        /// Every buffer whose room `reuse` keeps, once, so what is counted, what is trimmed and what
        /// is kept cannot come to name different ones.
        static constexpr auto buffers()
        {
            return std::tuple{ &PreparedModel::mPath, &PreparedModel::mParts, &PreparedModel::mChains,
                &PreparedModel::mFlipped, &PreparedModel::mTurns, &PreparedModel::mRefused };
        }

        /// The room the buffers `reuse` keeps grew to, in bytes: what the model costs lent, and
        /// what it goes on costing as a spare.
        std::size_t getRoomBytes() const
        {
            const auto room = [](const auto& buffer) {
                return buffer.capacity() * sizeof(typename std::remove_cvref_t<decltype(buffer)>::value_type);
            };
            return std::apply([&](const auto... buffer) { return (room(this->*buffer) + ...); }, buffers())
                + mStreams.getRoomBytes();
        }

        /// What the buffers hold of that room, in bytes: the model itself.
        std::size_t getContentBytes() const
        {
            const auto held = [](const auto& buffer) {
                return buffer.size() * sizeof(typename std::remove_cvref_t<decltype(buffer)>::value_type);
            };
            return std::apply([&](const auto... buffer) { return (held(this->*buffer) + ...); }, buffers())
                + mStreams.getContentBytes();
        }

        /// Makes room for the next model, keeping what the buffers grew.
        void reuse()
        {
            std::apply(
                [this](const auto... buffer) { reuseKeeping(*this, buffer..., &PreparedModel::mStreams); }, buffers());
        }

        /// Shrinks each buffer this model fills less than half of to what it holds (`Rtx::trimSlack`), once it is
        /// filled: what a model holds lent is then within twice its content, and not the room a larger model before
        /// it in the same spare grew. Measured over the exterior suite, a pool that kept every buffer whole held 730
        /// models from the fourth place on and grew from 42.8 to 59.5 MiB over the next three, each spare keeping the
        /// largest model it had held; one that trimmed at the reuse alone held the handheld's Repack's lent models at
        /// 170 MiB for 64 MiB of them.
        void trimSlack()
        {
            std::apply([this](const auto... buffer) { (Rtx::trimSlack(this->*buffer), ...); }, buffers());
            mStreams.trimSlack();
        }
    };

    /// One reference a prepared cell stands: which of the cell's models, where, and how big.
    struct PreparedRef
    {
        /// Into `PreparedCell::mModels`.
        std::uint32_t mModel = 0;

        ESM::RefNum mRefNum;

        /// The reference's own space to the world's — position, rotation and scale, composed as
        /// the game composes them for the transform it stands a clone under.
        osg::Matrixf mTransform;

        /// The model's radius at the reference's scale, which the size rule reads, and infinite
        /// for a model that emits and for a lamp whose light is carried: a lit window is a point of light
        /// long after it is a pixel, and the size rule measures a surface by what it covers of the
        /// screen.
        float mRadius = 0.0f;

        /// The gate the game decides its standing by — `Terrain::PagedCellRef::mGate`.
        std::uint32_t mGate = Terrain::sNoGate;

        /// Whether the reference is a lamp that gives light, so its model is a lamp body
        /// (`MeshInstance::mLampBody`).
        bool mLampBody = false;
    };

    /// One `LIGH` reference a cell stands: where it stands and what its record says. The record
    /// and not a light, because a light is a function of the hour — a flame flickers — and the
    /// frame builds one from this every walk (`Rtx::makeLight`).
    struct PreparedLight
    {
        /// The model's `AttachLight` node in the model's own space, which is where the game attaches
        /// the light (`SceneUtil::addLight`), and the origin for a model with none; and the
        /// reference's transform, which stands it in the world.
        osg::Vec3f mAnchor;
        osg::Matrixf mTransform;

        ESM::RefNum mRefNum;

        /// The gate the game decides its standing by — `Terrain::PagedCellRef::mGate`.
        std::uint32_t mGate = Terrain::sNoGate;

        SceneUtil::LightCommon mRecord;

        /// Whether the lamp's model holds nothing drawn, as the game marks the light it hangs on one
        /// (`SceneUtil::isEmptyOfBody`): a lamp with no body (`Shaders::LIGHT_BODILESS`).
        bool mBodiless = false;
    };

    /// What a thread hands the frame for one cell: its ground, the references that page, reduced
    /// the way the content files stack, the models they name, and the lights the paging never
    /// draws. Owned by the reader and lent to the frame, as a model is.
    struct PreparedCell : Lent
    {
        osg::Vec2i mCell;

        PreparedGround mGround;

        /// Every model the references name, once each.
        std::vector<PreparedModel*> mModels;

        std::vector<PreparedRef> mRefs;

        /// The `LIGH` references whose record casts where it is placed, whether or not the statics
        /// were read — `CellStreamer` says why the ring stands lamps at all.
        std::vector<PreparedLight> mLights;

        /// The models and the lamps of the cell this renderer cannot take, which only the frame's
        /// thread reports.
        std::vector<Refusal> mRefusals;

        /// What reading the cell computed from the content on the reader's thread: the models it
        /// read the first time, which a model named again does not cost.
        ContentStats mPreprocessed;

        void reuse()
        {
            reuseKeeping(*this, &PreparedCell::mGround, &PreparedCell::mModels, &PreparedCell::mRefs,
                &PreparedCell::mLights, &PreparedCell::mRefusals);
        }
    };

    /// What a thread hands the frame for one cell's groundcover: a reference a plant, and the
    /// models they name, read as groundcover. **Apart from the cell**, because grass stands near the
    /// eye alone while a cell stands across the whole reach: a cell read again for its grass would
    /// take its ground away until it was back. Owned by the reader and lent to the frame, as a cell is.
    struct PreparedGrass : Lent
    {
        osg::Vec2i mCell;

        /// Every model the references name, once each.
        std::vector<PreparedModel*> mModels;

        std::vector<PreparedRef> mRefs;

        /// The models this renderer cannot take, which only the frame's thread reports.
        std::vector<Refusal> mRefusals;

        /// What reading the grass computed from the content on the reader's thread.
        ContentStats mPreprocessed;

        void reuse() { reuseKeeping(*this, &PreparedGrass::mModels, &PreparedGrass::mRefs, &PreparedGrass::mRefusals); }
    };
}
