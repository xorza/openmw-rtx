#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Callback>
#include <osg/Camera>
#include <osg/Group>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/ref_ptr>
#include <osgUtil/UpdateVisitor>

#include <apps/openmw/mwrender/ground.hpp>
#include <apps/openmw/mwrender/renderer.hpp>
#include <apps/openmw/mwrender/rtx/rtxrenderer.hpp>
#include <apps/openmw/mwrender/rtx/run/framereport.hpp>
#include <apps/openmw/mwrender/rtx/run/runsetup.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <components/resource/bgsmfilemanager.hpp>
#include <components/resource/objectcache.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/renderer/sceneuploader.hpp>
#include <components/sdlutil/vsyncmode.hpp>
#include <components/shader/automaps.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender
{
    namespace
    {
        /// **The seam's promise, held where it is compiled**: what the engine calls inside
        /// `Engine::frame`'s update ends the process where it throws, and the three calls whose
        /// failures a player is told in words still throw. `RtxRenderer` says why.
        static_assert(noexcept(std::declval<RtxRenderer&>().createSceneRoot()));
        static_assert(noexcept(std::declval<RtxRenderer&>().listAssetsToPreload(
            std::declval<std::vector<VFS::Path::Normalized>&>(), std::declval<std::vector<VFS::Path::Normalized>&>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().notePreloaded(std::declval<const osg::Node&>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().addCell(nullptr)));
        static_assert(noexcept(std::declval<RtxRenderer&>().poseForIntersection(std::declval<osg::Drawable&>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().createGround(std::declval<const GroundSpec&>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().getGroundReach()));
        static_assert(noexcept(std::declval<RtxRenderer&>().getWindow()));
        static_assert(noexcept(std::declval<RtxRenderer&>().windowResized(0, 0, 0, 0)));
        static_assert(noexcept(std::declval<RtxRenderer&>().advance(0.0)));
        static_assert(noexcept(std::declval<RtxRenderer&>().updateTraversal()));
        static_assert(noexcept(std::declval<RtxRenderer&>().notifyCut()));
        static_assert(noexcept(std::declval<RtxRenderer&>().notifyWorldspaceChanged()));
        static_assert(noexcept(std::declval<RtxRenderer&>().createWorldView(std::declval<const OffscreenViewSpec&>())));
        static_assert(
            noexcept(std::declval<RtxRenderer&>().createSubjectView(std::declval<const OffscreenViewSpec&>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().createMapOverlay(std::declval<const MapOverlaySpec&>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().freezeFrame()));
        static_assert(noexcept(std::declval<RtxRenderer&>().renderGui()));
        static_assert(noexcept(std::declval<RtxRenderer&>().capture(std::declval<osg::Image&>(), 0, 0)));
        static_assert(noexcept(std::declval<RtxRenderer&>().saveScreenshot()));
        static_assert(noexcept(std::declval<RtxRenderer&>().setVSync(std::declval<SDLUtil::VSyncMode>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().awaitPresented()));
        static_assert(noexcept(std::declval<RtxRenderer&>().functionKey(0, std::declval<SDLUtil::KeyChange>())));
        static_assert(noexcept(std::declval<RtxRenderer&>().reloadShaders()));
        static_assert(noexcept(std::declval<RtxRenderer&>().setLiveShaderReload(false)));
        static_assert(noexcept(std::declval<const RtxRenderer&>().getUpscalers()));
        static_assert(noexcept(std::declval<const RtxRenderer&>().offersHdr()));
        static_assert(noexcept(std::declval<RtxRenderer&>().createGuiPlatform(
            1.0f, std::declval<VFS::Path::NormalizedView>(), std::declval<const std::filesystem::path&>())));
        static_assert(noexcept(std::declval<const RtxRenderer&>().support()));
        static_assert(noexcept(std::declval<RtxRenderer&>().getStartTick()));
        // Called where the cells change, inside the engine's update, whose catch would log a throw and repeat the
        // change over a renderer stopped mid-frame.
        static_assert(noexcept(std::declval<RtxRenderer&>().standWhole(std::declval<const SceneFrame&>(),
            std::declval<const WorldChanged&>(), std::declval<Loading::Listener&>())));

        static_assert(!noexcept(std::declval<RtxRenderer&>().renderFrame(std::declval<const SceneFrame&>())));
        static_assert(!noexcept(std::declval<RtxRenderer&>().prepareContent(
            std::declval<const MWWorld::ESMStore&>(), std::declval<Loading::Listener&>())));
        static_assert(!std::is_nothrow_constructible_v<RtxRenderer, const RendererSpec&>);

        /// Counts the traversals that reached the node it hangs on.
        class CountingCallback : public osg::NodeCallback
        {
        public:
            void operator()(osg::Node* node, osg::NodeVisitor* visitor) override
            {
                ++mReached;
                traverse(node, visitor);
            }

            std::uint32_t mReached = 0;
        };

        /// A camera with the world under it, the way a renderer hangs the scene root.
        struct Fixture
        {
            osg::ref_ptr<osg::Camera> mCamera = new osg::Camera;
            osg::ref_ptr<osgUtil::UpdateVisitor> mUpdateVisitor = new osgUtil::UpdateVisitor;
            osg::ref_ptr<osg::Group> mSceneRoot = new osg::Group;

            osg::ref_ptr<CountingCallback> mEye = new CountingCallback;
            osg::ref_ptr<CountingCallback> mWorld = new CountingCallback;

            Fixture()
            {
                mCamera->addUpdateCallback(mEye);
                mSceneRoot->addUpdateCallback(mWorld);
                mCamera->addChild(mSceneRoot);
            }
        };

        /// The eye is updated without the world being walked a second time: accepting on the camera ran every
        /// animation controller, `LightController` and `LightManager::update` twice in one frame at the same
        /// traversal number.
        TEST(RtxRendererTest, updatingTheEyeRunsTheCamerasCallbackAndNothingBelowIt)
        {
            Fixture fixture;

            fixture.mSceneRoot->accept(*fixture.mUpdateVisitor);
            ASSERT_EQ(fixture.mWorld->mReached, 1u);
            ASSERT_EQ(fixture.mEye->mReached, 0u) << "the camera is not below the scene root";

            const osg::NodeVisitor::TraversalMode was = fixture.mUpdateVisitor->getTraversalMode();
            RtxRenderer::updateEye(*fixture.mCamera, *fixture.mUpdateVisitor);

            EXPECT_EQ(fixture.mEye->mReached, 1u) << "the eye was not updated";
            EXPECT_EQ(fixture.mWorld->mReached, 1u) << "the world was walked twice in one frame";
            EXPECT_EQ(fixture.mUpdateVisitor->getTraversalMode(), was) << "the visitor was handed back changed";
        }

        /// The eye's callback belongs to `MWRender::Camera` — attached in its constructor, removed
        /// in its destructor — so a camera carrying none is a frame outside that object's life.
        /// Asking for the eye then is a no-op rather than a crash.
        TEST(RtxRendererTest, updatingTheEyeOfACameraWithNoCallbackDoesNothing)
        {
            Fixture fixture;
            fixture.mCamera->removeUpdateCallback(fixture.mEye);

            RtxRenderer::updateEye(*fixture.mCamera, *fixture.mUpdateVisitor);

            EXPECT_EQ(fixture.mEye->mReached, 0u);
            EXPECT_EQ(fixture.mWorld->mReached, 0u);
        }

        /// **A stepped run keeps what it built, unless it asks for the game's expiry, and a run on the wall keeps the
        /// setting**, in the caches kept by time, which start at the setting's five seconds; the materials' is one.
        TEST(RtxRendererTest, aSteppedRunNeverExpiresWhatItLoadedAndARunOnTheWallKeepsTheSetting)
        {
            constexpr double sSetting = 5.0;
            constexpr double sForever = std::numeric_limits<double>::infinity();
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({});

            Resource::ResourceSystem stepped(vfs.get(), sSetting, nullptr);
            RtxRenderer::setResourceExpiry(stepped, 1.0f / 60.0f, SteppedExpiry::Never);
            EXPECT_EQ(stepped.getBgsmFileManager()->getExpiryDelay(), sForever);

            Resource::ResourceSystem asPlayed(vfs.get(), sSetting, nullptr);
            RtxRenderer::setResourceExpiry(asPlayed, 1.0f / 60.0f, SteppedExpiry::AsTheGame);
            EXPECT_EQ(asPlayed.getBgsmFileManager()->getExpiryDelay(), sSetting);

            Resource::ResourceSystem walled(vfs.get(), sSetting, nullptr);
            RtxRenderer::setResourceExpiry(walled, std::nullopt, SteppedExpiry::Never);
            EXPECT_EQ(walled.getBgsmFileManager()->getExpiryDelay(), sSetting);
        }

        /// **The companion maps are found whatever the rasterizer's switches say**, both off here,
        /// and by the file names the settings give.
        TEST(RtxRendererTest, theCompanionMapsAreFoundWhateverTheRasterizersSwitchesSay)
        {
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({});
            Resource::ResourceSystem resources(vfs.get(), 5.0, nullptr);
            Resource::SceneManager& scene = *resources.getSceneManager();
            scene.setAutoMaps(Shader::AutoMapRules{ .mNormalMaps = false,
                .mNormalMapPattern = "_n",
                .mNormalHeightMapPattern = "_nh",
                .mSpecularMaps = false,
                .mSpecularMapPattern = "_spec" });
            RtxRenderer::setAutoMaps(scene);
            const Shader::AutoMapRules& maps = scene.getAutoMaps();
            EXPECT_TRUE(maps.mNormalMaps);
            EXPECT_TRUE(maps.mSpecularMaps);
            EXPECT_EQ(maps.mNormalMapPattern, "_n");
            EXPECT_EQ(maps.mNormalHeightMapPattern, "_nh");
            EXPECT_EQ(maps.mSpecularMapPattern, "_spec");
        }

        /// What the infinite delay promises of a cache: an item nothing references, last used at
        /// one second, is kept through an update a million seconds later — where the setting's
        /// five drop it at the same update.
        TEST(RtxRendererTest, anInfiniteDelayKeepsAnUnreferencedItemThatTheSettingDrops)
        {
            constexpr double sLater = 1.0e6;
            for (const double delay : { std::numeric_limits<double>::infinity(), 5.0 })
            {
                Resource::GenericObjectCache<std::string, osg::ref_ptr<osg::Object>> cache;
                cache.addEntryToObjectCache(std::string("model"), new osg::Group, 1.0);

                cache.update(sLater, delay);

                EXPECT_EQ(cache.getRefFromObjectCacheOrNone(std::string("model")).has_value(), delay > sLater)
                    << "at a delay of " << delay;
            }
        }

        /// **A frame drew the whole world where no cell was left to stand and nothing arrived**: of
        /// the nine frames three hand-overs and three counts make, the one that placed what was
        /// there and left nought.
        TEST(RtxRendererTest, aFrameIsWholeWhereNothingStandsAndNothingArrived)
        {
            using Kind = Rtx::SceneUpload::Kind;
            for (const Kind upload : { Kind::Placed, Kind::Extended, Kind::Rebuilt })
                for (const std::uint32_t left : { 0u, 1u, 352u })
                {
                    const FrameReport report{ .mUpload = Rtx::SceneUpload{ .mKind = upload }, .mCellsToStand = left };
                    EXPECT_EQ(report.lack().isWhole(), upload == Kind::Placed && left == 0)
                        << "upload " << static_cast<std::int32_t>(upload) << ", " << left << " cells to stand";
                }
        }
    }
}
