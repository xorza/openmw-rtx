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
#include <osg/Matrixf>
#include <osg/Node>
#include <osg/StateSet>
#include <osg/ref_ptr>

#include <components/rtx/common/letgo.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/mirror/reading/flipbook.hpp>
#include <components/rtx/mirror/walk/materialresolver.hpp>
#include <components/rtx/scene/packedstreams.hpp>

#include "nightday.hpp"

namespace NifOsg
{
    class AutoTransform;
}

namespace Rtx
{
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
}
