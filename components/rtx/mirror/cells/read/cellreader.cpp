#include "cellreader.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/Matrixf>
#include <osg/Node>
#include <osg/Transform>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/crashcatcher/crash.hpp>
#include <components/crashcatcher/crashnote.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/misc/result.hpp>
#include <components/rtx/common/finite.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/lampglow.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/sceneutil/lightutil.hpp>
#include <components/sceneutil/visitor.hpp>
#include <components/terrain/pagedcellref.hpp>

#include "cellworld.hpp"
#include "groundcoversource.hpp"
#include "preparedcell.hpp"
#include "preparedgrass.hpp"
#include "preparedground.hpp"

namespace Rtx
{
    namespace
    {
        osg::Matrixf transformOf(const Terrain::PagedCellRef& ref)
        {
            // Scaled per axis, as the paging scales it: a tree's model scale stands beside its reference's
            osg::Matrixf transform
                = Rtx::transformOf(ReferencePlace{ .mPosition = ref.mPosition, .mRotation = ref.mRotation });
            transform.preMultScale(ref.mScale);
            return transform;
        }

        /// The transform of `ref`, or nothing and a refusal naming `model` where it is not finite: a
        /// content file's position, rotation or scale that is not a number. The walk refuses the
        /// same at the top level of what it stands (`SceneExtractor`), where a NaN is a structure the
        /// trace walks to no answer every frame it stands.
        ///
        /// **Asked before the model is read**, so a model is read only for a reference that will stand: one read
        /// for a reference refused here was filed, lent to no cell, and so never given back.
        std::optional<osg::Matrixf> finiteTransformOf(
            const Terrain::PagedCellRef& ref, const VFS::Path::NormalizedView model, std::vector<Refusal>& refusals)
        {
            osg::Matrixf transform = transformOf(ref);
            if (isFinite(transform))
                return transform;

            refusals.push_back(Refusal{ .mKind = Refused::Model,
                .mName = std::string(model.value()),
                .mWhy = "a reference of it stands at a position, a rotation or a scale that is not a number" });
            return std::nullopt;
        }

        /// Where `SceneUtil::addLight` attaches a lamp's light in the model at `root`, under the root's own
        /// transform: the first node named `AttachLight` its visitor meets, or the root.
        osg::Vec3f anchorIn(const osg::Node& root)
        {
            // OSG's visitor API is non-const throughout, and the walk writes nothing.
            SceneUtil::FindByNameVisitor find("AttachLight");
            const_cast<osg::Node&>(root).accept(find);
            return find.mFoundNode != nullptr ? SceneUtil::anchorUnder(root, *find.mFoundNode) : osg::Vec3f();
        }

        /// The transform `root` itself carries, which stands over everything measured under it.
        osg::Matrixf ownTransform(const osg::Node& root)
        {
            return osg::Matrixf(osg::computeLocalToWorld(osg::NodePath{ const_cast<osg::Node*>(&root) }));
        }

        /// Whether the model at `root` holds nothing drawn, by the game's own rule for the light it hangs on one
        /// (`SceneUtil::addLight`), so a lamp is one kind whether the ring stands it or the game's graph does.
        bool holdsNothingDrawn(const osg::Node& root)
        {
            // OSG's visitor API is non-const throughout, and the walk writes nothing.
            return SceneUtil::isEmptyOfBody(const_cast<osg::Node&>(root));
        }
    }

    CellReader::CellReader(const CellWorld& world)
        : mStorage(*Crash::notNull(world.mStorage, "a reader of a world with no storage"))
        , mContent(*Crash::notNull(world.mContent, "a reader of a world with no content"))
        , mWorldspace(world.mWorldspace)
        , mMask(world.mMask)
        , mGroundcover(world.mGroundcover)
        , mStatics(world.mStatics)
        , mGround(*Crash::notNull(world.mGround, "a reader of a world with no land"), world.mWorldspace)
        , mComputed(world.mStore)
        , mWalk(world.mAbove)
        , mCollector(mStorage.makeCollector())
        , mGrassCollector(mGroundcover != nullptr ? mGroundcover->makeCollector() : nullptr)
    {
    }

    osg::ref_ptr<const osg::Image> CellReader::openImage(const VFS::Path::Normalized& path)
    {
        Result<osg::ref_ptr<const osg::Image>, std::string> image = mContent.getImage(path);
        return image.isOk() ? std::move(image).value() : nullptr;
    }

    PreparedModel* CellReader::readModel(const VFS::Path::NormalizedView path, const ModelUse use)
    {
        if (const auto known = mModelsByPath.find(ModelKey{ path.value(), use }); known != mModelsByPath.end())
            return *known;

        // The loader's parse and the walk after it, both over content a mod may have written wrong.
        const Crash::NoteScope noted("reading the model \"{}\"", path.value());
        const osg::ref_ptr<const osg::Node> node = mContent.getTemplate(path);
        if (node == nullptr)
            return nullptr;

        PreparedModel& model = mModels.take([&](PreparedModel& into) {
            into.mPath.assign(path.value());
            into.mTemplate = node;

            // The template's own bound, as `createChunk` measured a reference by it. Computed at
            // load for every template the game hands out, so this is a read.
            into.mRadius = node->getBound().radius();

            // The loader answers a file it cannot read with the error marker, which reads.
            mWalk.read(*node, mMask, into, mComputed);

            // A model with nothing left to stand holds no template: it is filed by its path so that
            // the next reference to it is not walked again, and nothing reads the graph of it.
            if (into.mParts.empty())
                into.mTemplate = nullptr;

            into.mUse = use;
            into.trimSlack();
            if (use != ModelUse::Groundcover)
                return;

            // At or above a half, and no blend: the alpha test upstream's groundcover chunk
            // overrides every state set below it with. A cut has no use for the blend's facts. The
            // lamps only where its chunk gathers them. And marked groundcover, whose cards' normals the trace
            // keeps pointing up on both faces, as upstream's groundcover shader lights them.
            for (PreparedPart& part : into.mParts)
            {
                MaterialReading& reading = part.mMaterial;
                if (!reading.mDescribed.has_value())
                    continue;

                reading.mDescribed->mAlphaMode = AlphaMode::Cutout;
                reading.mDescribed->mAlphaTest = AlphaTest{
                    .mReference = 128.0f / 255.0f,
                    .mPasses = Shaders::ALPHA_PASSES_AT | Shaders::ALPHA_PASSES_ABOVE,
                };
                reading.mDescribed->mLampLit = mGroundcover->lampLit();
                reading.mDescribed->mGroundcover = true;
                reading.mDiffuseFacts.reset();
                reading.mGroundcover = true;
            }
        });

        [[maybe_unused]] const bool fresh = mModelsByPath.insert(&model).second;
        assert(fresh && "a model filed twice");

        return &model;
    }

    const VFS::Path::Normalized& CellReader::modelPathOf(const ESM::RefId& record)
    {
        auto named = mModelPaths.find(record);
        if (named == mModelPaths.end())
        {
            VFS::Path::Normalized model = mStorage.getModel(record);
            if (!model.empty())
                model = Misc::ResourceHelpers::correctMeshPath(model);
            named = mModelPaths.emplace(record, std::move(model)).first;
        }

        return named->second;
    }

    const CellReader::LampModel& CellReader::lampModelOf(const ESM::RefId& lamp)
    {
        auto found = mLampModels.find(lamp);
        if (found == mLampModels.end())
        {
            const VFS::Path::Normalized& model = modelPathOf(lamp);
            const osg::ref_ptr<const osg::Node> node = model.empty() ? nullptr : mContent.getTemplate(model);
            LampModel read;
            if (node != nullptr)
            {
                const osg::Matrixf own = ownTransform(*node);
                const osg::Vec3f hung = anchorIn(*node);
                read = LampModel{ .mAnchor = hung * own,
                    .mBodiless = holdsNothingDrawn(*node),
                    .mGlowRadius = SceneUtil::glowRadiusOf(*node, hung) };
                if (read.mGlowRadius.has_value())
                    *read.mGlowRadius *= placedScale(own);
            }
            found = mLampModels.emplace(lamp, read).first;
        }

        return found->second;
    }

    PreparedCell& CellReader::read(const osg::Vec2i& cell, const std::stop_token& stop)
    {
        PreparedCell& prepared = mCells.take([&](PreparedCell& into) {
            fill(into, cell, stop);
            into.mPreprocessed = mComputed.mPreprocessor.takeStats();
        });
        mCells.lend(prepared);
        return prepared;
    }

    void CellReader::fill(PreparedCell& prepared, const osg::Vec2i& cell, const std::stop_token& stop)
    {
        prepared.mCell = cell;

        mGround.read(cell, prepared.mGround);

        for (PreparedLayer& layer : prepared.mGround.mLayers)
        {
            layer.mImage = openImage(layer.mPath);
            if (layer.mNormalPath.empty())
                continue;

            layer.mNormalImage = openImage(layer.mNormalPath);
            if (layer.mParallax && layer.mNormalImage != nullptr && carriesHeight(*layer.mNormalImage))
                layer.mRelief = mComputed.factsOf(*layer.mNormalImage).mAlphaRange;
        }

        // One cell at a time, which is the paging's near answer: containers page here as they do in the active grid's
        // own chunks, and the size rule thins them with distance. One walk of the cell's records answers the lamps too,
        // which the paging never stands: a reference is a lamp where its record is a `LIGH`, its light carried whether
        // or not the statics are read.
        mStorage.collect(1.0f, cell, mWorldspace, Terrain::RefKinds::Both, *mCollector, mRefScratch);

        for (const Terrain::PagedCellRef& ref : mRefScratch)
        {
            if (stop.stop_requested())
                return;
            const CarriedLamp lamp = readLamp(ref, prepared);
            if (mStatics)
                readStatic(ref, lamp, prepared);
        }

        // **Largest first, here off the frame**, so the placements the frame adopts in this order are a prefix to the
        // size rule (`CellPlacer::adoptPlacements`): a reference's parts share its radius. Stable, so equal radii keep
        // the order the references were read in and two runs of one walk place the same slots.
        std::ranges::stable_sort(prepared.mRefs, std::ranges::greater{}, &PreparedRef::mRadius);
    }

    CellReader::CarriedLamp CellReader::readLamp(const Terrain::PagedCellRef& ref, PreparedCell& prepared)
    {
        const std::optional<SceneUtil::LightCommon> record = mStorage.getLight(ref.mRefId);
        if (!record.has_value())
            return {};

        // Made once here to be judged, and again every walk to be stood, because a flame is a
        // function of the hour and whether a lamp is refused is not. A record off by default
        // casts nothing wherever it is placed, so it is not carried.
        const LampModel& model = lampModelOf(ref.mRefId);
        const osg::Matrixf transform = transformOf(ref);
        const Result<std::optional<Light>, std::string_view> made
            = makeLight(*record, model.mAnchor * transform, 0.0, static_cast<std::int32_t>(ref.mRefNum.mIndex));
        if (!made.isOk())
        {
            prepared.mRefusals.push_back(Refusal{
                .mKind = Refused::Lamp, .mName = ref.mRefId.toDebugString(), .mWhy = std::string(made.error()) });
            return {};
        }
        if (!made.value().has_value())
            return {};

        prepared.mLights.push_back(PreparedLight{
            .mAnchor = model.mAnchor,
            .mTransform = transform,
            .mRefNum = ref.mRefNum,
            .mGate = ref.mGate,
            .mRecord = *record,
            .mBodiless = model.mBodiless,
            .mGlowRadius = model.mGlowRadius,
        });
        return CarriedLamp{ .mCarried = true, .mGivesLight = givesLight(*record) };
    }

    void CellReader::readStatic(const Terrain::PagedCellRef& ref, const CarriedLamp lamp, PreparedCell& prepared)
    {
        // A reference naming no record is the content's to answer for, and the game draws
        // nothing for one either.
        if (Misc::ResourceHelpers::isHiddenMarker(ref.mRefId))
            return;

        const VFS::Path::Normalized& model = modelPathOf(ref.mRefId);
        if (model.empty())
            return;

        const std::optional<osg::Matrixf> transform = finiteTransformOf(ref, model, prepared.mRefusals);
        if (!transform.has_value())
            return;

        PreparedModel* read = readStanding(model, ModelUse::Reference, prepared.mRefusals);
        if (read == nullptr)
            return;

        addReference(*read,
            PreparedRef{
                .mRefNum = ref.mRefNum,
                .mTransform = *transform,
                .mRadius = lamp.mCarried || read->mEmits ? std::numeric_limits<float>::infinity()
                                                         : read->mRadius * ref.getMaxScale(),
                .mGate = ref.mGate,
                .mLampBody = lamp.mGivesLight,
            },
            prepared.mModels, prepared.mRefs);
    }

    PreparedModel* CellReader::readStanding(
        const VFS::Path::NormalizedView path, const ModelUse use, std::vector<Refusal>& refusals)
    {
        // A model this cannot read is a reference left out and refused, and never a cell
        // left out: a settled walk waits for every cell of the ring, and one that never came
        // would hold it for ever.
        PreparedModel* read = readModel(path, use);
        if (read == nullptr)
            return nullptr;

        if (!read->mRefused.empty())
            refusals.push_back(Refusal{ .mKind = Refused::Model, .mName = read->mPath, .mWhy = read->mRefused });

        return read->mParts.empty() ? nullptr : read;
    }

    void CellReader::addReference(PreparedModel& model, const PreparedRef& ref, std::vector<PreparedModel*>& models,
        std::vector<PreparedRef>& refs)
    {
        std::uint32_t index = 0;
        for (; index < models.size(); ++index)
            if (models[index] == &model)
                break;

        // One hold for the list, however many of its references stand the model.
        if (index == models.size())
        {
            models.push_back(&model);
            mModels.lend(model);
        }

        refs.push_back(ref);
        refs.back().mModel = index;
    }

    PreparedGrass& CellReader::readGrass(const osg::Vec2i& cell, const std::stop_token& stop)
    {
        PreparedGrass& prepared = mGrass.take([&](PreparedGrass& into) {
            into.mCell = cell;
            if (mGroundcover == nullptr)
                return;

            mRefScratch.clear();
            mGroundcover->collect(cell, *mGrassCollector, mRefScratch);
            for (const Terrain::PagedCellRef& ref : mRefScratch)
            {
                if (stop.stop_requested())
                    return;
                const VFS::Path::NormalizedView path = mGroundcover->modelOf(ref.mRefId);
                if (path.empty())
                    continue;

                const std::optional<osg::Matrixf> transform = finiteTransformOf(ref, path, into.mRefusals);
                if (!transform.has_value())
                    continue;

                PreparedModel* const read = readStanding(path, ModelUse::Groundcover, into.mRefusals);
                if (read == nullptr)
                    continue;

                // No size rule and no gate: a plant is small everywhere it stands, and no script
                // names a reference of a groundcover file.
                addReference(
                    *read, PreparedRef{ .mRefNum = ref.mRefNum, .mTransform = *transform }, into.mModels, into.mRefs);
            }
            into.mPreprocessed = mComputed.mPreprocessor.takeStats();
        });
        mGrass.lend(prepared);
        return prepared;
    }

    void CellReader::giveBack(PreparedCell& cell)
    {
        if (!mCells.release(cell))
            return;

        cell.reuse();
        mCells.give(cell);
    }

    void CellReader::giveBack(PreparedGrass& grass)
    {
        if (!mGrass.release(grass))
            return;

        grass.reuse();
        mGrass.give(grass);
    }

    ReaderMemory CellReader::measure() const
    {
        ReaderMemory measured;
        mModels.forEach([&](const PreparedModel& model, const bool spare) {
            const bool lent = model.mLent > 0;
            (spare ? measured.mSpareModels : lent ? measured.mLentModels : measured.mFiledModels) += 1;
            (spare ? measured.mSpareBytes : lent ? measured.mLentBytes : measured.mFiledBytes) += model.getRoomBytes();
            if (!spare)
                (lent ? measured.mLentContentBytes : measured.mFiledContentBytes) += model.getContentBytes();
        });
        return measured;
    }

    ReaderLent CellReader::getLent() const
    {
        return ReaderLent{
            .mCells = mCells.getHolds(), .mGrass = mGrass.getHolds(), .mModelHolds = mModels.getHolds()
        };
    }

    void CellReader::giveBack(PreparedModel& model)
    {
        if (!mModels.release(model))
            return;

        // Erased under the key it is still filed under, before `reuse` clears it.
        const auto filed = mModelsByPath.find(ModelKey{ model.mPath, model.mUse });
        Crash::contract(filed != mModelsByPath.end(), "a model given back that was never filed");
        mModelsByPath.erase(filed);

        model.reuse();
        mModels.give(model);
    }
}
