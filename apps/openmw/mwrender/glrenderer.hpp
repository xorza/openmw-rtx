#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <vector>

#include <SDL3/SDL_video.h>
#include <osg/Timer>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/rtx/frame/upscale.hpp>
#include <components/sdlutil/graphicslistener.hpp>
#include <components/sdlutil/vsyncmode.hpp>
#include <components/settings/categories.hpp>
#include <components/vfs/pathutil.hpp>

#include "ground.hpp"
#include "renderer.hpp"
#include "rendermode.hpp"

namespace osgViewer
{
    class Viewer;
}

namespace Resource
{
    class ResourceSystem;
}

namespace MyGUIPlatform
{
    class OSGTexture;
}

namespace osg
{
    class Camera;
    class Geometry;
    class FrameBufferObject;
    class Group;
    class Texture2D;
}

namespace VFS
{
    class Manager;
}

namespace SceneUtil
{
    class AsyncScreenCaptureOperation;
    class LightManager;
    class SelectDepthFormatOperation;

    namespace Color
    {
        class SelectColorFormatOperation;
    }
}

namespace Stereo
{
    class Manager;
}

namespace MWRender
{
    class CopyFramebufferToTextureCallback;
    class GlWindow;
    class FrameCapture;
    class GlWorld;
    class PostProcessor;
    class ScreenshotManager;
    class GlMapOverlay;

    /// The picture as OpenSceneGraph draws it: a GL window, a viewer and upstream's frame loop.
    ///
    /// **The rasterizer is gathered and not rewritten.** Every threading, realize and traversal
    /// decision here is upstream's, moved rather than rewritten, which is what makes "does the other
    /// renderer do this correctly" answerable by comparison. Its picture is upstream's but for the
    /// changes `.notes/UPSTREAM.md` records: four the ray tracer needs, the frame shown scaled into the window
    /// (`applyPresentation`), and the gamma its canvas applies in its last draw.
    class GlRenderer final : public Renderer
    {
    public:
        explicit GlRenderer(const RendererSpec& spec);
        ~GlRenderer() override;

        float getGroundReach() const override;
        SDL_Window* getWindow() const override;

        osg::ref_ptr<osg::Group> createSceneRoot() override;

        PostProcessor* getPostProcessor() override;

        /// The scene manager's GLSL and the chain's, both from source; and the chain's live reload,
        /// beside the shader manager's. Upstream's `debug` package did both by hand.
        std::string_view reloadShaders() override;
        std::string_view setLiveShaderReload(bool enabled) override;

        /// `PostProcessor::disableDynamicShaders`: the techniques scripts enabled are dropped.
        void forgetScriptState() override;

        void advance(double simulationTime) override;
        void eventTraversal() override;
        void updateTraversal() override;
        void describeFrame(const SceneFrame& frame) override;

        std::unique_ptr<Ground> createGround(const GroundSpec& spec) override;
        std::unique_ptr<OffscreenView> createWorldView(const OffscreenViewSpec& spec) override;
        std::unique_ptr<SubjectView> createSubjectView(const OffscreenViewSpec& spec) override;

        MyGUI::ITexture& freezeFrame() override;

        void renderGui() override;
        void beginLoading() override;
        void endLoading() override;

        void capture(osg::Image& image, std::int32_t width, std::int32_t height) override;
        void saveScreenshot() override;

        void suspendDraw() override;
        void resumeDraw() override;

        osgUtil::IncrementalCompileOperation* getCompileOperation() const override;

        void setVSync(SDLUtil::VSyncMode mode) override;
        const RenderSupport& support() const override;
        std::span<const Rtx::UpscalerChoice> getUpscalers() const override;

        void addCell(const MWWorld::CellStore* cell) override;
        void removeCell(const MWWorld::CellStore* cell) override;
        void addWaterRippleEmitter(const MWWorld::Ptr& ptr) override;
        void removeWaterRippleEmitter(const MWWorld::Ptr& ptr) override;
        void emitWaterRipple(const Misc::WorldPosition& position) override;
        void notifyWorldspaceChanged() override;
        void listAssetsToPreload(
            std::vector<VFS::Path::Normalized>& models, std::vector<VFS::Path::Normalized>& textures) override;

        std::unique_ptr<MyGUIPlatform::Platform> createGuiPlatform(
            float scalingFactor, VFS::Path::NormalizedView resourcePath, const std::filesystem::path& logPath) override;

        osg::Timer_t getStartTick() const override;

        /// Into the viewer's queue, for the handlers it carries: the stats overlay's keys, and
        /// the resize its own handlers reposition by. The graphics context follows the window too.
        void beginEvents() override;
        std::string_view functionKey(std::int32_t index, SDLUtil::KeyChange change) override;
        void windowResized(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) override;

        /// Upstream's camera blit for the world map's overlay, hung under the traversal root.
        std::unique_ptr<MapOverlay> createMapOverlay(const MapOverlaySpec& spec) override;

        /*internal:*/
        /// The overlay that exists, or null: told by `GlMapOverlay` as it comes and goes, so this
        /// renderer can take its drawn cameras down once a frame, between the traversals, as
        /// upstream's `WindowManager::onFrame` did.
        void setMapOverlay(GlMapOverlay* overlay) { mMapOverlay = overlay; }

    protected:
        void drawFrame(const SceneFrame& frame, const AsideSpan& aside) override;
        void configureResources(Resource::ResourceSystem& resources) override;
        void onAttachWorld(RenderingManager& world, osg::Group& worldRoot, SceneUtil::UnrefQueue& released) override;
        void onDetachWorld() override;
        void adoptTraversalRoot(osg::Group& root) override;
        void applyViewMask() override;
        void applyWorldShown() override;
        bool toggleOwnRenderMode(RenderMode mode) override;
        void applyChangedSettings(const Settings::CategorySettingVector& changed) override;
        void applyLoadingBudget(double targetFrameRate) override;

        /// The post-processor at the frame's size, the frame remade where its size moved, and the
        /// present pass told where the frame lands.
        void applyPresentation() override;

    private:
        /// The overlay the debug keys toggle, and the per-frame dump `OPENMW_OSG_STATS_FILE` asks
        /// for. Both are OSG's, so both are this renderer's to install and to write.
        void installStatsOverlay(const VFS::Manager& vfs);

        /// One frame of the dump, into `mStatsFile`.
        void reportStats(std::uint32_t frameNumber);

        /// Makes the SDL window and the OpenGL context in it, retrying at half the antialiasing
        /// each time the driver refuses. Upstream's loop, unchanged.
        void createWindow();

        /// The frame texture at `mFrameSize` where `mFramed`, and none otherwise; then `wireFrame`. A
        /// texture and a framebuffer of their own rather than the old ones resized, because a draw
        /// thread still drawing the frame before may hold the old ones.
        void makeFrame();

        /// Points what draws the frame and what reads it at the frame texture, or at the window
        /// where there is none.
        void wireFrame();

        /// The present pass's quad, over where the frame lands in the window.
        void placeFrame();

        /// Spreads the compiling of what a loader hands over across frames.
        ///
        /// **Decided here, because whether there is anything to compile is this renderer's own
        /// question**: a ray tracer builds no OpenGL objects and keeps none.
        void compileIncrementally();

        std::int32_t mMaxTextureUnits = 0;

        /// Where `OPENMW_OSG_STATS_FILE` is written, or closed where nothing asked for it.
        std::ofstream mStatsFile;

        /// How many frames behind the dump runs: the draw thread reports a frame's figures after the
        /// main thread has moved on, and three frames is where they have all landed.
        static constexpr std::uint32_t sStatsReportDelay = 3;

        /// Before the viewer, so it goes after it. The base holds the camera and is destroyed last,
        /// so releasing the viewer does not on its own release the context the camera points at.
        std::unique_ptr<GlWindow> mWindow;

        osg::ref_ptr<osgViewer::Viewer> mViewer;

        /// What the update traversal runs with while the world is shown: the viewer's own, read
        /// once, because nothing but a cover ever writes it.
        std::uint32_t mShownUpdateMask = 0;

        /// What the compiler was given per frame before a loading screen took the whole of it.
        double mLoadingIcoMin = 0.0;
        std::uint32_t mLoadingIcoMax = 0;

        /// Writes `mask` to the master camera and to the stereo pair, which are no-ops in mono.
        void cull(std::uint32_t mask);

        osg::ref_ptr<SceneUtil::SelectDepthFormatOperation> mSelectDepthFormatOperation;
        osg::ref_ptr<SceneUtil::Color::SelectColorFormatOperation> mSelectColorFormatOperation;

        std::unique_ptr<Stereo::Manager> mStereoManager;

        std::unique_ptr<ScreenshotManager> mScreenshotManager;

        /// The scene root this renderer made for the game, held from `createSceneRoot` until
        /// `onAttachWorld` hands it to the world that lights through it.
        osg::ref_ptr<SceneUtil::LightManager> mSceneRoot;

        /// Everything the rasterizer builds around the world, for as long as there is one.
        std::unique_ptr<GlWorld> mWorld;

        /// What was traversed before the world's chain went above it, and is again once it goes.
        osg::ref_ptr<osg::Group> mWorldlessRoot;

        /// Borrowed: the map window owns it, through `GlobalMap`, and says when it goes.
        GlMapOverlay* mMapOverlay = nullptr;

        /// The last frame, copied off the framebuffer where it stands: upstream's loading-screen
        /// texture and its copy callback, made the first time the screen asks for them.
        osg::ref_ptr<osg::Texture2D> mFrozenFrame;
        osg::ref_ptr<CopyFramebufferToTextureCallback> mFreezeFrame;
        std::unique_ptr<MyGUIPlatform::OSGTexture> mFrozenFrameTexture;

        /// **The frame texture**: what the post-processor's last pass and the interface draw into
        /// where the frame is shown scaled, and what `mPresent` draws into the window. A frame that
        /// fills the window pixel for pixel — Native, stereo's included — is drawn straight into it
        /// as upstream's was, with no pass to copy it there, and these are null.
        bool mFramed = false;
        osg::Vec2i mFrameSize;
        osg::ref_ptr<osg::Texture2D> mFrame;
        osg::ref_ptr<osg::FrameBufferObject> mFrameFbo;

        /// Clears the window and draws `mFrame` over where it lands, last of the frame's cameras.
        osg::ref_ptr<osg::Camera> mPresent;
        osg::ref_ptr<osg::Geometry> mPresentQuad;

        /// The interface's camera. Null until the interface exists.
        osg::ref_ptr<osg::Camera> mGuiCamera;

        /// The screenshot key's reader of the finished frame, made at the first shot.
        osg::ref_ptr<FrameCapture> mScreenshot;
    };
}
