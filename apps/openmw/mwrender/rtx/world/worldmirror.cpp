#include "worldmirror.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <osg/Geometry>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/PositionAttitudeTransform>
#include <osg/Referenced>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/openmw/mwrender/rtx/run/mirrorknobs.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <apps/openmw/mwrender/searules.hpp>
#include <apps/openmw/mwrender/sky.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/weather.hpp>
#include <components/contentstore/store.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/misc/worldposition.hpp>
#include <components/nifosg/nifloader.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/mirror/cells/contentmemory.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/mirror/cells/worldaround.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/meshreader.hpp>
#include <components/rtx/mirror/reading/released.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/prepare/contentpreparation.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/sceneholder.hpp>
#include <components/rtx/renderer/sceneuploader.hpp>
#include <components/rtx/residency/residency.hpp>
#include <components/rtx/residency/texturefeed.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/meshtable.hpp>
#include <components/rtx/scene/ripple.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/sceneutil/unrefqueue.hpp>
#include <components/terrain/storage.hpp>
#include <components/terrain/world.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>
#include <components/vfs/recursivedirectoryiterator.hpp> // IWYU pragma: keep: the range whole, which a call returns by value

#include "classmasks.hpp"
#include "scenecontent.hpp"
#include "tracedgroundcover.hpp"

namespace MWRender
{
    namespace
    {
        /// Which child the ring's day-night switches show: the game's mode, whose value is the
        /// child's index as the ring's is, or the child each file opens on where the game drives
        /// no switch.
        Rtx::NightDayMode nightDayOf(const WorldState& world)
        {
            static_assert(static_cast<std::uint32_t>(Rtx::NightDayMode::Default) == MWWorld::Default
                && static_cast<std::uint32_t>(Rtx::NightDayMode::ExteriorNight) == MWWorld::ExteriorNight
                && static_cast<std::uint32_t>(Rtx::NightDayMode::InteriorDay) == MWWorld::InteriorDay);

            if (!world.mNightDayMode.has_value())
                return Rtx::NightDayMode::Authored;

            assert(*world.mNightDayMode <= MWWorld::InteriorDay && "a day-night mode the ring has no name for");
            return static_cast<Rtx::NightDayMode>(*world.mNightDayMode);
        }

        /// What each walk over the one extractor is anchored at: four roots the walk cannot tell apart by
        /// structure. The world's is nought, which `SceneExtractor::extract` calls a caller that walks one
        /// whole graph.
        namespace Anchor
        {
            constexpr std::size_t World = 0;
            constexpr std::size_t Sea = 1;
            constexpr std::size_t Rain = 2;
            constexpr std::size_t Effect = 3;
        }

        /// What the world walk may see: `sWorldTraversal`, without the player or the actors where the eye's
        /// view mask leaves them out. Those two only, because the trace's ray mask hides every other class
        /// the view leaves out, and a walk past an actor would stand it in the class the player keeps on.
        constexpr osg::Node::NodeMask worldTraversal(const std::uint32_t view)
        {
            constexpr osg::Node::NodeMask walkedByView = Mask_Player | Mask_Actor;

            return sWorldTraversal & ~(walkedByView & ~view);
        }
    }

    WorldMirror::WorldMirror(const MirrorKnobs& knobs, ContentStore::Store* const store,
        Rtx::SceneIdentities& identities, Rtx::WalkContext& walk)
        : mStore(store)
        , mWalk(walk)
        , mScene(identities, Rtx::sWorldRoom)
        , mKnobs(knobs)
        , mExtractor(mScene, mWalk, Rtx::sWorldExtractorRoom, Rtx::HoldTier::Near)
        , mTraversal(worldTraversal(~0u))
    {
        mRing.setMinSize(knobs.mMinSize);
        if (knobs.mDigests)
            mScene.keepDigests();
        // The sky is not mirrored: the engine rebuilds it every frame, so walking it churns the identity maps
        // and makes every frame a full rebuild. The simple water is the local map's copy of the sea, which
        // would be placed twice. Only the one hidden bit is excluded, so the update traversal still reaches a
        // hidden bone.
        mExtractor.setTraversalMask(mTraversal);

        // Where the engine stamps its identities: the cell roots under the scene root and the
        // reference roots under those, and the player beside the cells (`MWRender::Objects`).
        mExtractor.setStampDepth(2);

        // What is left of the two is the sea, which this renderer stands: upstream's plane, as
        // `MWRender::Water` makes it, on a transform a frame moves.
        mExtractor.setWaterMask(Mask_Water);

        osg::ref_ptr<osg::Geometry> sea = createSeaGeometry();
        sea->setNodeMask(Mask_Water);
        sea->setName("Sea Geometry");
        mSea = new osg::PositionAttitudeTransform;
        mSea->setName("Sea Root");
        mSea->addChild(sea);

        // The roots the game marks, so a camera's cull mask can keep or leave out what stands
        // under them — `describeView` reads the same table the other way.
        for (const ClassMask& held : sClassMasks)
            if (held.mClass != Rtx::InstanceClass::Static)
                mExtractor.setClassMask(held.mClass, held.mNodes);
    }

    void WorldMirror::attach(Resource::ResourceSystem& resources, SceneUtil::UnrefQueue& released)
    {
        mContent = std::make_unique<SceneContent>(*resources.getSceneManager());
        mReleasing = &released;

        // Every texture the content holds, so the frame's cache of their facts never rehashes on
        // the frame that meets one more: one walk of the directory, at load.
        std::size_t textures = 0;
        for ([[maybe_unused]] const VFS::Path::Normalized& file :
            resources.getVFS()->getRecursiveDirectoryIterator(VFS::Path::NormalizedView("textures/")))
            ++textures;
        mWalk.mContent.mFacts.reserve(textures);
    }

    void WorldMirror::release(Rtx::Released& released)
    {
        if (mReleasing == nullptr)
        {
            released.clear();
            return;
        }

        // One handover for the whole batch, so a frame that lets go of many objects allocates the
        // batch and its share alone.
        if (!released.isEmpty())
            mReleasing->push(std::make_shared<std::vector<osg::ref_ptr<const osg::Referenced>>>(released.take()));
    }

    WorldMirror::~WorldMirror()
    {
        assert((std::uncaught_exceptions() > 0 || mScene.isEmpty()) && "a world detached and still standing rows");
    }

    void WorldMirror::detach()
    {
        // The ring's thread reads the storages the world owns, so it is stopped either way. On the way out of an
        // exception a frame threw the scene is whatever the throw left, and nothing of it is dropped: the asserts of
        // the ring's drops and of the retire would stand between the throw and its message.
        if (std::uncaught_exceptions() > 0)
            mRing.stop();
        else
        {
            // A world with nothing in it stops the thread.
            mRing.follow(Rtx::WorldAround{});
            mExtractor.openDetach();
            mRing.releaseHolds();
            mExtractor.closeDetach();
            release(mExtractor.getReleased());
        }
        mReleasing = nullptr;

        mGroundcover.reset();
        mContent.reset();
    }

    void WorldMirror::growGroundcover(const MWWorld::GroundcoverStore& store)
    {
        assert(mGroundcover == nullptr && "the default worldspace's ground made twice for one world");

        if (mKnobs.mGroundcoverReach > 0.0f)
            mGroundcover
                = std::make_unique<TracedGroundcover>(store, mKnobs.mGroundcoverDensity, mKnobs.mGroundcoverLampLit);
    }

    Rtx::ContentMemory WorldMirror::getContentMemory()
    {
        const Rtx::MeshTable& meshes = mScene.meshes();
        const Rtx::DeformerTable& deformers = mScene.deformers();
        const auto count = [](const auto& run) { return static_cast<std::uint32_t>(run.size()); };
        return Rtx::ContentMemory{
            .mVertexEnd = meshes.getVertexRuns().getEnd(),
            .mVerticesUsed = meshes.getVertexRuns().getUsed(),
            .mIndexEnd = meshes.getIndexRuns().getEnd(),
            .mIndicesUsed = meshes.getIndexRuns().getUsed(),
            .mRestingVertices = meshes.getRestingGeometry().mVertices,
            .mRestingIndices = meshes.getRestingGeometry().mIndices,
            .mVertexHoles = static_cast<std::uint32_t>(meshes.getVertexRuns().getHoleCount()),
            .mIndexHoles = static_cast<std::uint32_t>(meshes.getIndexRuns().getHoleCount()),
            .mGeometryBytes = meshes.getGeometryBytes(),
            .mLayerEnd = count(mScene.materials().getLayers()),
            .mMaskEnd = mScene.materials().getMaskRuns().getEnd(),
            .mRigRunEnd = count(deformers.getRuns()),
            .mInfluenceEnd = count(deformers.getInfluences()),
            .mOffsetEnd = count(deformers.getMorphOffsets()),
            .mPoseEnd = count(deformers.getPoses()),
            .mBindVertexEnd = deformers.getBindVertexCount(),
            .mRestingTextures = static_cast<std::uint32_t>(mScene.textures().getResting().getCount()),
            .mReader = mRing.getReaderMemory(),
            .mRing = mRing.countStanding(),
        };
    }

    void WorldMirror::standSea(const MWWorld::CellStore& cell)
    {
        const MWWorld::Cell& stood = *cell.getCell();
        mSeaCentre = stood.isExterior() ? seaCentre(stood.getGridX(), stood.getGridY()) : osg::Vec2f(0.f, 0.f);
    }

    void WorldMirror::setViewMask(const std::uint32_t view)
    {
        mTraversal = worldTraversal(view);
        mExtractor.setTraversalMask(mTraversal);
    }

    Rtx::ExtractionStats WorldMirror::mirror(const SceneFrame& frame, const osg::Matrixd& view)
    {
        const std::size_t frameNumber = frame.mWhen.getFrameNumber();

        // Whatever the loader hides with has to be inside what this mask excludes. A loader nobody has told
        // yet hides with nothing and passes: this catches the engine moving the bit.
        assert((NifOsg::Loader::getHiddenNodeMask() & ~static_cast<std::uint32_t>(Mask_UpdateVisitor)) == 0
            && "the loader hides with a bit the walk's mask does not exclude");

        // The world's clock and not this renderer's, or the controllers would run while the game
        // was paused.
        mExtractor.stepClock(
            frame.mWhen.getSimulationTime(), frame.mPaused ? 0.0 : static_cast<double>(frame.mDeltaTime));

        // What goes is the lists a walk refills wholesale; the meshes, materials and textures stay
        // because the structures were built from them, and the placements because they are
        // addressed by slot.
        mScene.clearPlacement();

        // What the weather drops, walked as a second root, because the sky's mask keeps the world
        // walk out of that subtree: the same systems the rasterizer draws, stood at the eye.
        const osg::Matrixd inverseView = osg::Matrixd::inverse(view);
        const Misc::WorldPosition eye(inverseView.getTrans());
        mEye = eye.narrowed();

        // Before anything is described, since every list the walk refills is described about it.
        mScene.setOrigin(Rtx::SceneOrigin::nearest(eye));

        // And the eye every billboard in the world turns to, which the rasterizer's cull hands its
        // `AutoTransform`s and each walk has to be told.
        const Rtx::WalkTold told{ .mFrame = frameNumber, .mEye = Rtx::viewBasisOf(inverseView) };
        mExtractor.extractPrecipitation(frame.mPrecipitation.getRainNode(), eye, Anchor::Rain, told);
        mExtractor.extractPrecipitation(frame.mPrecipitation.getParticleNode(), eye, Anchor::Effect, told);

        // The sea, where the frame says there is one: hidden by its mask otherwise, as the
        // rasterizer's `updateVisible` hid the same plane, so the walk leaves no placement of it.
        mSea->setPosition(osg::Vec3f(mSeaCentre.x(), mSeaCentre.y(), frame.mWorld.mWater.mHeight));
        mSea->setNodeMask(frame.mWorld.mWater.isShown() ? ~0u : 0u);
        mExtractor.extract(*mSea, osg::Matrixd::identity(), Anchor::Sea, told);

        // The eye, the reach, the world's own grid, the hour and the day-night mode, said once to
        // the ring: what the game has stood for itself is what the ring may not stand again, and
        // its lamps burn and its windows light at the world's clock as the graph's do.
        Terrain::Storage* const ground = frame.mTerrain.getStorage();
        const ESM::RefId worldspace = frame.mTerrain.getWorldspace();
        mGrid = ground != nullptr ? Rtx::CellGrid(ground->getCellWorldSize(worldspace)) : Rtx::CellGrid();

        const Rtx::WorldAround around{
            .mWorld = {
                .mStorage = &frame.mObjectStorage,
                .mGround = ground,
                .mContent = mContent.get(),
                // The rasterizer grows grass in the default worldspace alone (`GlRenderer::createGround`).
                .mGroundcover = worldspace == ESM::Cell::sDefaultWorldspaceId ? mGroundcover.get() : nullptr,
                .mWorldspace = worldspace,
                .mGrid = mGrid,
                // The world's mask and never the walk's own: a moving mask makes `Rtx::CellStreamer::forget`
                // read the ring from nothing, and the player bit moves while the camera settles.
                .mMask = sWorldTraversal,
                // What the world's walk walks every reference root under, below.
                .mAbove = frame.mScene.getStateSet(),
                .mStatics = mKnobs.mDistantStatics,
                .mStore = mStore,
            },
            .mEye = mEye,
            .mReach = getReach(),
            .mGroundcoverReach = mKnobs.mGroundcoverReach,
            .mActiveGrid = frame.mTerrain.getActiveGrid(),
            .mExterior = frame.mWorld.mLocation == Location::Exterior,
            .mSimulationTime = frame.mWhen.getSimulationTime(),
            .mNightDay = nightDayOf(frame.mWorld),
            .mSight = mSight,
        };

        // Told once a frame, because what the graph does not hold is the frame's to say: the precipitation
        // walk cannot, being a subtree. `collect` says which frame the ring stands for.
        mRing.follow(around);

        // One walk over the whole graph, where every path is already distinct, and the one that stands the
        // references the game said jumped.
        Rtx::SceneExtractor::WorldWalk walk(mExtractor, frame.mScene, Anchor::World,
            Rtx::WalkTold{ .mFrame = frameNumber, .mEye = told.mEye, .mJumped = frame.mJumped });

        // Inside the same walk, not beside it: what the ring stands is part of the same frame as everything else, and
        // under the walk's own frame, so a frame walked twice adopts once.
        mRing.collect(frameNumber, told.mEye);
        Rtx::ExtractionStats found = walk.close();

        // What the walks did not find has gone: the graph is the whole world every frame, which makes mark and
        // sweep sound. After every walk of the frame, because the sweep bumps the epoch the next walk is
        // measured against.
        mExtractor.retire();
        release(mExtractor.getReleased());

        // Taken once after every walk and not by a walk: the precipitation and sea walks' counts go nowhere
        // and the sky's sheets are read between walks, so a count a walk took with it was lost.
        found.mPreprocessed.mOnFrame += mWalk.mContent.mPreprocessor.takeStats();

        return found;
    }

    void WorldMirror::addRipples(const std::span<const WaterRing> rings)
    {
        for (const WaterRing& ring : rings)
            mScene.addRipple(Rtx::RippleImpulse{ .mAt = ring.mAt, .mSize = ring.mSize });
    }

    Rtx::SceneUpload WorldMirror::hand(
        Rtx::SceneHolder& scenes, Rtx::Residency& residency, Rtx::TextureFeed& feed, Rtx::FrameSpend& spend)
    {
        return Rtx::handScene(scenes,
            Rtx::SceneHanding{ .mSlot = Rtx::SceneSlot::world(),
                .mScene = mScene,
                .mResidency = residency,
                .mFeed = feed,
                .mComposites = &mComposites,
                .mSpend = &spend,
                .mShares = mRing.isSettled() ? Rtx::Residency::Shares::whole() : Rtx::Residency::Shares{} });
    }

}
