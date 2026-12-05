#include <cstdint>
#include <filesystem>

#include <gtest/gtest.h>

#include <osg/Camera>
#include <osg/FrameStamp>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/mirror/extractor/fixture.hpp>
#include <apps/components_tests/rtx/support/fakeland.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/openmw/mwrender/objectstorage.hpp>
#include <apps/openmw/mwrender/rtx/mirrorknobs.hpp>
#include <apps/openmw/mwrender/rtx/tracedterrain.hpp>
#include <apps/openmw/mwrender/rtx/worldmirror.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <apps/openmw/mwrender/sky.hpp>
#include <apps/openmw/mwrender/skystate.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <components/contentstore/store.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/nifosg/nifloader.hpp>
#include <components/resource/bgsmfilemanager.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/niffilemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/resource/sptfilemanager.hpp>
#include <components/rtx/mirror/cells/cellworld.hpp>
#include <components/rtx/mirror/cells/predictedbands.hpp>
#include <components/rtx/mirror/extractionstats.hpp>
#include <components/rtx/preprocess/contentpass.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/contentstats.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>

namespace MWRender
{
    namespace
    {
        /// A frame with two unstamped bodies in it and nothing else: no weather, no water, no
        /// cells for the ring — the mirror is never attached, so the ring's world is unreadable —
        /// and the eye at the origin. Unstamped, so each is known by its place among its
        /// siblings, which is the one way a body's identity can move while the body stays.
        /// A ring that stands no ground past the loaded cells.
        struct NoDistance final : StandingGround
        {
            bool standsGround(const osg::Vec2i&) const override { return false; }
            std::span<const Rtx::Placement> placementsIn(const osg::Vec2i&) const override { return {}; }
            Rtx::PredictedBands& getPredictedBands() const override { return mBands; }

            mutable Rtx::PredictedBands mBands;
        };

        struct TwoBodyFrame
        {
            VFS::Manager mVfs;
            Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };
            Resource::ImageManager mImages{ &mVfs, mBudget };
            Resource::NifFileManager mNifs{ &mVfs, mBudget, nullptr };
            Resource::BgsmFileManager mMaterials{ &mVfs, 0 };
            Resource::SptFileManager mTrees{ &mVfs, 0 };
            Resource::SceneManager mScenes{ &mVfs, &mImages, &mNifs, &mMaterials, &mTrees, mBudget };

            osg::ref_ptr<osg::Group> mRoot = new osg::Group;
            osg::ref_ptr<osg::MatrixTransform> mFirst = new osg::MatrixTransform(osg::Matrix::translate(1.0, 0.0, 0.0));
            osg::ref_ptr<osg::MatrixTransform> mSecond
                = new osg::MatrixTransform(osg::Matrix::translate(5.0, 0.0, 0.0));

            osg::ref_ptr<osg::Group> mSkyRoot = new osg::Group;
            osg::ref_ptr<osg::Camera> mCamera = new osg::Camera;
            Precipitation mPrecipitation{ mSkyRoot, mCamera, &mScenes };

            Rtx::Testing::FakeLand mLand;
            NoDistance mNoDistance;
            osg::ref_ptr<osg::Group> mGroundRoot = new osg::Group;
            TracedTerrain mTerrain{ *mGroundRoot, *mGroundRoot, mLand, mScenes, mNoDistance, Mask_Terrain,
                ESM::Cell::sDefaultWorldspaceId };
            ObjectStorage mObjects;

            osg::FrameStamp mWhen;
            SkyState mSky;
            WorldState mWorld;
            EyeState mEye;

            TwoBodyFrame()
            {
                osg::ref_ptr<osg::Geometry> shared = Rtx::Testing::makeQuad();
                mFirst->addChild(shared);
                mSecond->addChild(shared);
                mRoot->addChild(mFirst);
                mRoot->addChild(mSecond);
            }

            /// This world as frame `number` sees it.
            SceneFrame frame(std::uint32_t number)
            {
                mWhen.setFrameNumber(number);
                return SceneFrame{
                    .mScene = *mRoot,
                    .mWhen = mWhen,
                    .mSky = mSky,
                    .mPrecipitation = mPrecipitation,
                    .mWorld = mWorld,
                    .mEye = mEye,
                    .mTerrain = mTerrain,
                    .mObjectStorage = mObjects,
                };
            }
        };

        /// What the walk stopped finding is gone from the scene the hand-over takes: a sweep run after the
        /// frame would trace a slot the walk no longer met once more where it last stood, as the player's body
        /// stamped afresh on every cell drew as a double one frame behind. A stamp is for a node's life, so
        /// the identity that moves here is structural: the second body shifts into the first's place when the
        /// first goes. What must not stand beside it is its own old slot.
        TEST(RtxWorldMirrorTest, whatTheWalkStoppedFindingIsGoneBeforeTheHandOver)
        {
            TwoBodyFrame world;
            Rtx::SceneIdentities identities;
            WorldMirror mirror(MWRender::MirrorKnobs{}, nullptr, identities);
            const osg::Matrixd view = osg::Matrixd::identity();

            const Rtx::ExtractionStats both = mirror.mirror(world.frame(1), view);
            ASSERT_EQ(both.mInstances, 2u);
            ASSERT_EQ(mirror.getScene().placements().getCounts().mPlaced, 2u);
            ASSERT_EQ(Rtx::Testing::placedAt(mirror.getScene(), Rtx::PlacementIndex(0)), osg::Vec3f(1.0f, 0.0f, 0.0f));
            ASSERT_EQ(Rtx::Testing::placedAt(mirror.getScene(), Rtx::PlacementIndex(1)), osg::Vec3f(5.0f, 0.0f, 0.0f));

            // The first goes and the second moves on: one placement, in the first's slot, standing
            // where the second is now — and not that beside the second's old slot at where it was.
            world.mRoot->removeChild(world.mFirst);
            world.mSecond->setMatrix(osg::Matrix::translate(9.0, 0.0, 0.0));
            const Rtx::ExtractionStats shifted = mirror.mirror(world.frame(2), view);
            EXPECT_EQ(shifted.mInstances, 1u);
            EXPECT_EQ(shifted.mRestood, 0u);
            EXPECT_EQ(mirror.getScene().placements().getCounts().mPlaced, 1u) << "the second's old slot still stands";
            EXPECT_EQ(Rtx::Testing::placedAt(mirror.getScene(), Rtx::PlacementIndex(0)), osg::Vec3f(9.0f, 0.0f, 0.0f));
            EXPECT_FALSE(mirror.getScene().placements().isPlaced(Rtx::PlacementIndex(1))) << "the old slot was kept";

            // And a body the graph let go of is placed nowhere on the frame it went.
            world.mRoot->removeChild(world.mSecond);
            const Rtx::ExtractionStats gone = mirror.mirror(world.frame(3), view);
            EXPECT_EQ(gone.mInstances, 0u);
            EXPECT_EQ(mirror.getScene().placements().getCounts().mPlaced, 0u) << "a slot traced after its body went";
        }

        /// **The scene's origin is the corner nearest the frame's eye, whatever eye came before**, so a place's
        /// picture is the place's wherever the eye came from. An eye 5,000 east is nearest the corner a tile
        /// east, and back at 3,000 the world's own.
        TEST(RtxWorldMirrorTest, theScenesOriginIsTheCornerNearestTheFramesEye)
        {
            TwoBodyFrame world;
            Rtx::SceneIdentities identities;
            WorldMirror mirror(MWRender::MirrorKnobs{}, nullptr, identities);
            const auto eyeAt = [](const double east) { return osg::Matrixd::translate(-east, 0.0, 0.0); };

            mirror.mirror(world.frame(1), eyeAt(5000.0));
            EXPECT_EQ(mirror.getScene().getOrigin().getTile(), osg::Vec2i(1, 0));

            mirror.mirror(world.frame(2), eyeAt(3000.0));
            EXPECT_EQ(mirror.getScene().getOrigin(), Rtx::SceneOrigin());

            // Where the bodies stand in the world is no origin's.
            EXPECT_EQ(Rtx::Testing::placedAt(mirror.getScene(), Rtx::PlacementIndex(0)), osg::Vec3f(1.0f, 0.0f, 0.0f));

            // A mirror goes standing nothing.
            world.mRoot->removeChildren(0, world.mRoot->getNumChildren());
            mirror.mirror(world.frame(3), eyeAt(3000.0));
        }

        /// **What the frame's thread computes from the content is counted once, by the frame that
        /// follows it**, however many walks the frame makes and whatever ran between them. The sky's
        /// sheets are averaged where the world is attached, before any walk, and the rain and the
        /// sea are walks whose own counts go nowhere; a count one of them took with it was lost.
        TEST(RtxWorldMirrorTest, whatTheFramesThreadPreprocessedIsCountedOnceByTheNextFrame)
        {
            TwoBodyFrame world;
            Rtx::SceneIdentities identities;
            WorldMirror mirror(MWRender::MirrorKnobs{}, nullptr, identities);
            const osg::Matrixd view = osg::Matrixd::identity();

            osg::ref_ptr<osg::Image> sheet = Rtx::Testing::makeImage("textures/sheet.dds", 2, 2);
            std::ignore = mirror.getWalkContext().mContent.factsOf(*sheet);

            const Rtx::ExtractionStats first = mirror.mirror(world.frame(1), view);
            EXPECT_EQ(first.mPreprocessed.mOnFrame.at(Rtx::ContentPassId::FileFacts).mAsked, 1u)
                << "what ran before the first walk was lost";
            EXPECT_EQ(first.mPreprocessed.mOnFrame.at(Rtx::ContentPassId::Shape).mAsked, 1u)
                << "the one quad both bodies share";

            const Rtx::ExtractionStats second = mirror.mirror(world.frame(2), view);
            EXPECT_EQ(second.mPreprocessed.mOnFrame.at(Rtx::ContentPassId::FileFacts).mAsked, 0u) << "counted twice";
            EXPECT_EQ(second.mPreprocessed.mOnFrame.at(Rtx::ContentPassId::Shape).mAsked, 0u);

            // A mirror goes standing nothing.
            world.mRoot->removeChildren(0, world.mRoot->getNumChildren());
            mirror.mirror(world.frame(3), view);
        }

        /// **The frame's thread asks the store nothing**: the sea, which stands in no model, is folded where the frame
        /// reads it, its one ask no hit, and the store the mirror was made with is neither read nor written.
        TEST(RtxWorldMirrorTest, theFramesThreadAsksTheStoreNothing)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            std::filesystem::remove_all(folder);
            TwoBodyFrame world;
            world.mRoot->removeChildren(0, world.mRoot->getNumChildren());
            const osg::Matrixd view = osg::Matrixd::identity();

            ContentStore::Store store(folder, Rtx::sContentStorePolicy);
            store.flush();
            Rtx::SceneIdentities identities;
            WorldMirror mirror(MWRender::MirrorKnobs{}, &store, identities);
            world.mWorld.mWater.mEnabled = true;
            const Rtx::PassStats frame
                = mirror.mirror(world.frame(1), view).mPreprocessed.mOnFrame.at(Rtx::ContentPassId::Shape);
            EXPECT_EQ(frame.mAsked, 1u) << "the sea";
            EXPECT_EQ(frame.mHits, 0u);
            EXPECT_EQ(frame.mKeyBytes, 0u) << "a key made for no store";

            // A mirror goes standing nothing.
            world.mWorld.mWater.mEnabled = false;
            mirror.mirror(world.frame(2), view);
            store.flush();
            const ContentStore::Stats asked = store.getStats();
            EXPECT_EQ(asked.mFound + asked.mMissed, 0u) << "the frame read the store";
            EXPECT_EQ(asked.mWritten, 0u) << "the frame wrote the store";
        }

        /// **The player is the one thing a mirror leaves out on a question about the eye.** Every
        /// other exclusion is a fact about the subtree — the sky is drawn by the trace, the simple
        /// water is a duplicate — and this one is what the eye's view mask keeps, as the rasterizer
        /// culls by it: the game keeps the player in, a script's static camera included, and a host
        /// whose camera stands inside the body takes them out.
        TEST(RtxWorldMirrorTest, thePlayerAndTheActorsAreWalkedWhereTheViewMaskKeepsThem)
        {
            Rtx::SceneIdentities identities;
            WorldMirror mirror(MWRender::MirrorKnobs{}, nullptr, identities);

            const osg::Node::NodeMask playing = mirror.getTraversalMask();
            EXPECT_NE(playing & Mask_Player, 0u) << "a game somebody is playing draws them";
            EXPECT_EQ(playing & Mask_Terrain, 0u) << "the intersector's ground is not the ring's";
            EXPECT_EQ(playing & Mask_UpdateVisitor, 0u) << "and what the content hides stays hidden";

            mirror.setViewMask(~0u & ~static_cast<std::uint32_t>(Mask_Player));
            const osg::Node::NodeMask watching = mirror.getTraversalMask();
            EXPECT_EQ(watching & Mask_Player, 0u);

            // **And nothing else moved with it.** The mask carries the sky, the sun, the duplicate
            // water and whatever the content hid, and a recompute that dropped one of those would
            // trace a world with no ground or draw the sea twice.
            EXPECT_EQ(watching, playing & ~static_cast<osg::Node::NodeMask>(Mask_Player));

            // **`tws` takes the actors out of the walk and leaves the player in it**, because the
            // two share a class: the ray mask still meets the player, and would meet every actor a
            // walk went on placing.
            mirror.setViewMask(~sToggleWorldMask);
            const osg::Node::NodeMask hidden = mirror.getTraversalMask();
            EXPECT_EQ(hidden, playing & ~static_cast<osg::Node::NodeMask>(Mask_Actor));

            mirror.setViewMask(~0u);
            EXPECT_EQ(mirror.getTraversalMask(), playing) << "and it comes back";
        }

        /// What the content hides is left out whether or not the loader has been told which bit hides:
        /// `NifOsg::VisController` stamps `Mask_UpdateVisitor` on a node its data says is not there, and the
        /// loader learns that bit from `RenderingManager`, which the engine builds after the renderer. A mask
        /// asking the loader would subtract nought and every hidden node be traced.
        ///
        /// The loader is left untold here, which is the state the mirror is really built in.
        TEST(RtxWorldMirrorTest, whatTheContentHidesIsLeftOutBeforeTheLoaderIsToldWhichBitHides)
        {
            const std::uint32_t told = NifOsg::Loader::getHiddenNodeMask();
            NifOsg::Loader::setHiddenNodeMask(0);

            Rtx::SceneIdentities identities;
            const osg::Node::NodeMask mask
                = WorldMirror(MWRender::MirrorKnobs{}, nullptr, identities).getTraversalMask();

            NifOsg::Loader::setHiddenNodeMask(told);

            EXPECT_EQ(mask & Mask_UpdateVisitor, 0u) << "a node the content hid is walked";
        }
    }
}
