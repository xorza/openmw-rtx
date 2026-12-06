#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <SDL3/SDL_video.h>
#include <osg/Matrixd>
#include <osg/Timer>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/openmw/mwrender/ground.hpp>
#include <apps/openmw/mwrender/renderer.hpp>
#include <components/esm/refid.hpp>
#include <components/rtx/common/bufferpool.hpp>
#include <components/rtx/common/cardaddress.hpp>
#include <components/rtx/common/stepped.hpp>
#include <components/rtx/frame/frameextents.hpp>
#include <components/rtx/frame/framepast.hpp>
#include <components/rtx/frame/upscale.hpp>
#include <components/rtx/mirror/drawableposer.hpp>
#include <components/rtx/mirror/released.hpp>
#include <components/rtx/preprocess/texturehands.hpp>
#include <components/rtx/renderer/frameimage.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/frametimehistogram.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/verticalsync.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/sdlutil/vsyncmode.hpp>
#include <components/settings/categories.hpp>
#include <components/vfs/pathutil.hpp>

#include "debugwalk.hpp"
#include "framereader.hpp"
#include "framereport.hpp"
#include "frametimer.hpp"
#include "rippleemitters.hpp"
#include "rtxrun.hpp"
#include "rtxwindow.hpp"
#include "skyreader.hpp"
#include "traceclocks.hpp"
#include "viewqueue.hpp"
#include "worldmirror.hpp"

namespace Resource
{
    class ImageManager;
    class ResourceSystem;
    class SceneManager;
}

namespace MyGUI
{
    class ITexture;
}

namespace osg
{
    class Camera;
    class FrameStamp;
    class Image;
    class Stats;
    class Texture2D;
}

namespace osgUtil
{
    class UpdateVisitor;
}

namespace ContentStore
{
    class Store;
}

namespace Rtx
{
    class ImageDerivation;
    class ModelDerivation;
    class PoseUpdate;
    class TextureHands;
}

namespace MyGUIRtx
{
    class RenderManager;
}

namespace MWRender
{
    class HeaderSources;
    class KeptSources;
    class TracedView;
    enum class ViewKind;

    /// The picture as rays find it: a window, a mirror of the scene graph, and a trace. It names no
    /// graphics API — the constructor asks `createBackend` for the backend the run names — and initialises
    /// no OpenGL anywhere: the window is an SDL surface the backend builds on. It drives the frame
    /// itself, the scene-graph half of what `osgViewer::Viewer` does, with no cull because rays go
    /// everywhere; the mirror runs after the update traversal and the present after the mirror.
    ///
    /// The seam calls are `noexcept` but the constructor, `prepareContent` and `renderFrame`,
    /// whose failures a player is told in words. The engine calls the rest inside `Engine::frame`'s update,
    /// which logs what it catches and goes on: a cell change stopped halfway, over a renderer stopped
    /// mid-frame, is no game to go on with, so a throw there ends the process where it was thrown.
    class RtxRenderer final : public Renderer
    {
    public:
        /// Throws naming what stopped it — no loader, no device that qualifies, an upscale mode this
        /// build cannot provide — and never falls back to the other renderer. `run` is the
        /// harness's, and outlives this; null is a played session, made from `[RTX]` and the
        /// played answers.
        explicit RtxRenderer(const RendererSpec& spec, const RtxSetup* run = nullptr);
        ~RtxRenderer() override;

        /// Pinned: its run points at its own played answers where no host installed one, and its
        /// poser at state inside its mirror.
        RtxRenderer(const RtxRenderer&) = delete;
        RtxRenderer& operator=(const RtxRenderer&) = delete;

        /// Which card the backend runs on, for the harness's card watch.
        Rtx::CardAddress getCardAddress() const;

        /// What the backend's upscaler takes from the trace, for a harness that refuses a run its
        /// upscaler cannot trace (`Rtx::Renderer::getUpscalerInput`).
        Rtx::UpscalerInput getUpscalerInput() const;

        /// What the backend traces and shows a frame at, for a harness whose run is planned by them
        /// (`Rtx::GuiRenderer::getExtents`).
        Rtx::FrameExtents getExtents() const;

        /// A plain group: the lights are gathered on this renderer's own walk, so nothing here
        /// wants a light manager's method.
        osg::ref_ptr<osg::Group> createSceneRoot() noexcept override;

        void listAssetsToPreload(
            std::vector<VFS::Path::Normalized>& models, std::vector<VFS::Path::Normalized>& textures) noexcept override;

        /// On the preload worker, and so with no word of the frame's phase: the ring's `MaterialsAhead` takes it
        /// under its own lock.
        void notePreloaded(const osg::Node& model) noexcept override;

        /// Where the sea stands: `WorldMirror::standSea` says why a cell decides it.
        void addCell(const MWWorld::CellStore* cell) noexcept override;

        /// The cell's wading actors stop wading.
        void removeCell(const MWWorld::CellStore* cell) noexcept override;

        /// What disturbs the water, as `RippleEmitters` keeps it: an actor that may wade, and a
        /// strike on the surface.
        void addWaterRippleEmitter(const MWWorld::Ptr& ptr) noexcept override;
        void removeWaterRippleEmitter(const MWWorld::Ptr& ptr) noexcept override;
        void emitWaterRipple(const Misc::WorldPosition& position) noexcept override;
        void poseForIntersection(osg::Drawable& drawable) noexcept override;

        /// A `TracedGround`: the storage, the worldspace and the active grid, and no chunks.
        std::unique_ptr<Ground> createGround(const GroundSpec& spec) noexcept override;

        float getGroundReach() const noexcept override;
        SDL_Window* getWindow() const noexcept override { return mWindow.get(); }

        /// Into the presentation, which the next frame's fit sizes the trace and the surface to.
        void windowResized(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) noexcept override;

        void advance(double simulationTime) noexcept override;
        void updateTraversal() noexcept override;

        void notifyCut() noexcept override;

        /// The wake goes with the worldspace's water: the backend's ripple field and the strikes
        /// not yet pressed. A cut inside one keeps both, as the rasterizer keeps its ripples.
        void notifyWorldspaceChanged() noexcept override;

        /// A trace into a texture the GUI draws from. A picture of the world traces against the
        /// scene this renderer holds; a subject that stands in no cell is mirrored into a scene of
        /// its own.
        std::unique_ptr<OffscreenView> createWorldView(const OffscreenViewSpec& spec) noexcept override;
        std::unique_ptr<SubjectView> createSubjectView(const OffscreenViewSpec& spec) noexcept override;

        /// A `TracedOverlay`: the explored cells composited in main memory and mirrored into the
        /// interface.
        std::unique_ptr<MapOverlay> createMapOverlay(const MapOverlaySpec& spec) noexcept override;

        /// The frame just presented, read back into a GUI texture. One black texel before anything
        /// has been presented, which is the very first load.
        MyGUI::ITexture& freezeFrame() noexcept override;

        /// The interface over whatever was last traced, and the frame onto the screen, between two
        /// frames: a loading screen's present. A frame presents through `present` itself.
        void renderGui() noexcept override;

        /// A step of its own on the loading screen, where the kernels are not all made by the time
        /// the content is read: `Rtx::Renderer::awaitKernels`; and the content's preparation beside it.
        void prepareContent(const MWWorld::ESMStore& store, Loading::Listener& listener) override;
        void standWhole(
            const SceneFrame& frame, const WorldChanged& changed, Loading::Listener& listener) noexcept override;

        /// How long a wait for the world to stand whole goes on bringing it no nearer before the world is shown as it
        /// stands: the harness's own patience for a stop's world (`RtxTool::sStallMs`).
        static constexpr std::chrono::seconds sStandWholePatience{ 10 };

        void capture(osg::Image& image, std::int32_t width, std::int32_t height) noexcept override;
        void saveScreenshot() noexcept override;

        /// A present mode: off is mailbox rather than immediate, and adaptive is relaxed FIFO.
        void setVSync(SDLUtil::VSyncMode mode) noexcept override;
        void awaitPresented() noexcept override;
        const RenderSupport& support() const noexcept override;

        /// Declined, each with its reason (`sNoStatsOverlays`, `sKernelsCompiledIn`): what they ask is drawn and
        /// compiled by the rasterizer alone. Any key but F3 and F4 is taken, and does nothing.
        std::string_view functionKey(std::int32_t index, SDLUtil::KeyChange change) noexcept override;
        std::string_view reloadShaders() noexcept override;
        std::string_view setLiveShaderReload(bool enabled) noexcept override;
        std::span<const Rtx::UpscalerChoice> getUpscalers() const noexcept override;

        std::unique_ptr<MyGUIPlatform::Platform> createGuiPlatform(float scalingFactor,
            VFS::Path::NormalizedView resourcePath, const std::filesystem::path& logPath) noexcept override;

        osg::Timer_t getStartTick() const noexcept override { return mStartTick; }

        /*internal:*/
        /// Runs the camera's own update callback and nothing below it: the scene is walked from its
        /// own root, for a node path that must not start at an `ABSOLUTE_RF` camera, and accepting
        /// on the camera afterwards would run every controller twice at one traversal number. A
        /// camera carrying no callback is left alone.
        static void updateEye(osg::Camera& camera, osgUtil::UpdateVisitor& visitor);

        /// Keeps everything a stepped run builds for as long as the run lasts, and leaves a run on the wall to
        /// `[Cells] cache expiry delay`. An expiry is decided on a loading thread and keeps what is
        /// referenced at that moment, which the other loading threads change: behind the PBR mods' textures
        /// two runs of one build dropped different models and laid the scene out two ways from
        /// `island-crossing` on. What is read from files is kept by the caches' budget instead, which a stepped
        /// run is held to as well: no run on the desk passes it, and one that does has no memory to keep more.
        static void setResourceExpiry(
            Resource::ResourceSystem& resources, const std::optional<float>& step, SteppedExpiry expiry);

        /// Has `scene` look for every model's `_n` and `_spec` maps whatever `[Shaders] auto use object normal
        /// maps` and `specular maps` say: those are the rasterizer's, and a replacer's companion maps are what
        /// the trace reads. The file names stay the settings'.
        static void setAutoMaps(Resource::SceneManager& scene);

        /// The pictures inside the interface this renderer holds, for the harness to find the
        /// game's own map tile in.
        ViewQueue& getViews() { return mViews; }

        /// Draws the pictures asked for since the last frame — `ViewQueue::draw` with this
        /// renderer's budget of world views — and answers how long that took. From the frame's
        /// own `Views` phase.
        double drawViews();

        /// The same from the run's hook, where a picture is wanted before the next frame: each draw stands under a
        /// residency frame of its own, and a picture that awaits what residency owes its scene is drawn again once the
        /// feed has made it, `sStopDrawsMost` times at most.
        void drawViewsAtStop();

    protected:
        void drawFrame(const SceneFrame& frame, const AsideSpan& aside) override;

        /// No GLSL is compiled here, so no model is given a program: the shader visitor is off, and
        /// a model's state is read as the loader left it.
        void configureResources(Resource::ResourceSystem& resources) noexcept override;

        void onAttachWorld(
            RenderingManager& world, osg::Group& worldRoot, SceneUtil::UnrefQueue& released) noexcept override;
        void onDetachWorld() noexcept override;

        void adoptTraversalRoot(osg::Group& root) noexcept override;

        /// The walk is told the world's view mask, and the trace reads it off the seam. A cover is
        /// asked at the frame, which neither walks nor traces under one.
        void applyViewMask() noexcept override
        {
            expectGameCall();
            mMirror.setViewMask(worldViewMask());
        }
        void applyWorldShown() noexcept override
        {
            expectGameCall();
            mMirror.setViewMask(worldViewMask());
        }

        void applyChangedSettings(const Settings::CategorySettingVector& changed) noexcept override;

    private:
        /// Logs how the stretch a cut or a change of worldspace ends ran, and starts the next.
        void closeStretch();

        /// A picture of `kind`, traced on the frame thread's walk context: the one body behind
        /// `createWorldView` and `createSubjectView`.
        std::unique_ptr<TracedView> traceView(const OffscreenViewSpec& spec, ViewKind kind);

        /// Builds everything from the setup, which is spent here. Delegated to, so `mRun` can bind
        /// to `mPlayed` where the host installed none and the setup can be a temporary either way.
        RtxRenderer(const RendererSpec& spec, const RtxSetup* run, const RunSetup& setup);

        /// Where a frame stands, asserted at every entry point: `renderFrame`'s order is the one the mirror,
        /// the pictures, the backend and the run's hook agree on, and a call out of turn is a nested frame the
        /// backend cannot tell from a frame.
        enum class Phase
        {
            /// Between two frames, which is where the engine's own calls land.
            Between,

            /// The graph is being mirrored.
            Walking,

            /// The scene is being handed to the backend.
            Placing,

            /// The pictures asked for since the last frame are being drawn.
            Views,

            /// The world's own trace is being recorded.
            Tracing,

            /// The run's hook has the frame: it may draw pictures, read the backend and act on the game as
            /// its update would, but not present or open another frame.
            Run,

            /// The interface is being drawn and the frame presented.
            Gui,
        };

        /// **A call the game makes**, a world event or a request: between two frames, or from the run's hook, which
        /// acts on the game as its update would. What a world event changes the next frame's walk reads.
        void expectGameCall() const { mPhase.expect(Phase::Between, Phase::Run); }

        /// **A call of the engine's own loop or of setting the renderer up**: between two frames alone, never from the
        /// run's hook, which a frame's own steps would meet half done.
        void expectEngineCall() const { mPhase.expect(Phase::Between); }

        /// Traces the world the walk has just mirrored and closes the report. Its refusals (an empty world, a
        /// camera with no roll) are no reason not to present, so they end here and not in `renderFrame`.
        /// `since` is how long the frame before this one stood for, or nothing on the first.
        void traceWorld(
            const SceneFrame& frame, const osg::Matrixd& view, FrameReport& report, std::optional<double> since);

        /// One frame under a cover: the world walked from `view` and handed over, residency's frame opened and closed,
        /// and no trace and no present. What `standWhole` loops, the frame stamp advanced before each, so the ring
        /// adopts on every one.
        void coverFrame(const SceneFrame& frame, const osg::Matrixd& view, FrameReport& report);

        /// Waits the frame behind out and reads what the device answered for it, into the report.
        void finishBehind(FrameReport& report);

        /// Hands the scene the walk built to the backend, timing the three halves of it into the
        /// report, and says whether it was rebuilt from nothing.
        void handOver(const SceneFrame& frame, FrameReport& report);

        /// The eye's half of the frame, which is the host's to say; the world's half is `trace`'s. Nothing for
        /// a camera the builder refused, which is reported once.
        std::optional<Rtx::FrameRequest> describeTrace(const SceneFrame& frame, const osg::Matrixd& view);

        /// Says in the log why the camera builder refused this frame's eye, the first time it does.
        void refuseEye(std::string_view why);

        /// Traces one frame from `request`, with the world the frame stands in read into it, and
        /// closes the report with what it came to.
        void trace(
            const SceneFrame& frame, Rtx::FrameRequest request, FrameReport& report, std::optional<double> since);

        /// What a measured stop is allowed to look at beyond the report.
        FrameContext describeContext();

        /// Hands MyGUI's triangles to the renderer, where there is a GUI up at all.
        void drawGui();

        /// Sizes the trace, the surface and the viewport to the presentation as `RtxWindow::fit` settles it. Asked by
        /// every frame that presents, the world's and a loading screen's, since the interface is laid out for the
        /// presentation the moment the window moves, and a load draws none of the world's frames.
        void fitWindow();

        /// Whose frame a present ends: the world's, which leaves the renderer and starts the game's update, or
        /// one the interface draws of its own inside that update, a stretch of `Rtx::Timing::Interface`.
        enum class PresentOf
        {
            World,
            Interface,
        };

        /// Draws the interface over the frame as it stands and presents it: the one end of a frame, from
        /// `Phase::Gui` back to `Phase::Between`.
        void present(PresentOf whose);

        Rtx::Stepped<Phase> mPhase{ Phase::Between };

        ViewQueue mViews;

        /// What the pictures' sweeps let go of in a draw of the queue, handed to the mirror's queue
        /// after it. Kept and refilled: `Released::take` keeps its room.
        Rtx::Released mPictureReleases;

        /// How many pictures of the world one frame draws; the rest wait. Three, because a cell crossing asks
        /// for a row of three map tiles and a fresh load for nine.
        static constexpr std::uint32_t sWorldViewsPerFrame = 3;

        /// What a stop draws its pictures over at most: an ask of the feed, its arrival stood, and the redraw that
        /// reads it, with room for a block the device answers a draw late.
        static constexpr std::uint32_t sStopDrawsMost = 8;

        /// MyGUI's backend, which `createGuiPlatform` makes and the window manager owns. Never null
        /// where a frame runs, because the window manager outlives every frame.
        MyGUIRtx::RenderManager* mGui = nullptr;

        /// The run a played session is, for a host that installed none. Before `mRun`, which binds
        /// to it then.
        PlayedRun mPlayed;

        /// The run this renderer answers to per frame: the harness's, which outlives this, or `mPlayed`.
        RtxRun& mRun;

        /// `RunSetup::mInterface`: read by every frame's `drawGui`.
        bool mInterface;

        /// `RunSetup::mStandsAtChange`: what `standWhole` holds the game until it stands.
        Rtx::HoldTier mStandsAtChange;

        /// `RunSetup::mKernels`: what `prepareContent` waits for.
        Rtx::KernelSet mKernels;

        /// Before the backend, whose surface is on it: the members below die first.
        RtxWindow mWindow;

        /// Made here because there is no viewer to make it, and held because the frame is driven
        /// from it.
        osg::ref_ptr<Rtx::PoseUpdate> mUpdateVisitor;

        /// Where `advance` measures reference time from, and the origin the profiler's spans are
        /// stamped against.
        osg::Timer_t mStartTick = 0;

        std::unique_ptr<Rtx::Renderer> mRenderer;

        /// **What the made chains are read into** (`Rtx::TextureHands::sPoolBytes`): ahead of everything that holds one
        /// of its buffers, the hands and residency's arrivals, so it goes after the last.
        Rtx::BufferPool mTexelPool{ Rtx::TextureHands::sPoolBytes };

        /// **What stands of every scene on the device** (`Rtx::Residency`): made once the backend says its arenas, and
        /// told of each frame's start and end around every hand-over.
        std::optional<Rtx::Residency> mResidency;

        /// What the settings or the command line upscale by, which a stop may set aside (`RtxRun::getUpscale`)
        /// and a menu moves. Taken at the next frame's start, so one place changes the targets, ahead of the
        /// camera built for them.
        Rtx::Upscale mUpscale = Rtx::Upscale::Off;

        /// What the menu changed since the last frame, set at the next frame's start as `mUpscale` is: each can
        /// rebuild the targets or the swapchain and fail, and a failure inside a `noexcept` call ends the
        /// process unexplained.
        struct PendingSettings
        {
            std::optional<std::uint32_t> mAnisotropy;
            std::optional<float> mGamma;
            std::optional<bool> mIndirectLighting;
            std::optional<std::uint32_t> mBounceRays;
            std::optional<Rtx::VerticalSync> mVerticalSync;
        };
        PendingSettings mPending;

        /// The frame a loading screen holds up, and what a screenshot reads. After the backend, because the
        /// frozen frame's slot is in the backend's table and goes back before the table does.
        FrameReader mFrames;

        /// The content's derived data kept across sessions (`RunSetup::mContentStore`), or null. Before the
        /// mirror, so its going finishes what the mirror's passes handed it to write.
        std::unique_ptr<ContentStore::Store> mContentStore;

        /// The source textures' records, with the store they stand beside or null: handed back to it before it goes.
        std::unique_ptr<KeptSources> mKeptSources;

        /// What is derived of a file where a loader first reads it (`Rtx::ImageDerivation`), on as many preprocessors
        /// as the chains' threads. After the store it asks; handed to the image manager, which calls it on every
        /// loader's thread, and taken back before this goes (`mDerivesHeaders`).
        std::unique_ptr<Rtx::ImageDerivation> mDerivation;

        /// What is derived of a model where a loader first loads it (`Rtx::ModelDerivation`): each geometry's fold,
        /// kept on it. After the store it asks; handed to the scene manager and taken back before this goes
        /// (`mDerivesModels`).
        std::unique_ptr<Rtx::ModelDerivation> mModelDerivation;

        /// Where every texture's texels come from, read and with their chains made again on half the processors
        /// (`Rtx::TextureHands`). After the store its threads write to, before residency and the mirror that ask it.
        std::unique_ptr<Rtx::TextureHands> mHands;

        /// Where every scene this renderer's slots meet takes its identity: the world's and every traced view's.
        /// Before the mirror, whose scene takes one, and every view.
        Rtx::SceneIdentities mSceneIdentities;

        /// The engine's scene graph mirrored into what a ray can meet, and the hand-over that
        /// puts it on the device.
        WorldMirror mMirror;

        /// What poses a deforming drawable a ray cast on the CPU reaches, at the mirror's numbers.
        Rtx::DrawablePoser mPoser{ mMirror.getWalkContext().mTraversals };

        /// What the game says about the sky, turned into what the trace is handed. Attached where
        /// the mirror is, because the sheets it holds are the mirror's scene's.
        SkyReader mSky;

        /// What disturbs the water this frame, decided game-side and pressed into the trace's
        /// ripple field.
        RippleEmitters mRipples;

        /// What the host said the next traced frame's past is worth, `notifyCut` and
        /// `notifyWorldspaceChanged`, kept until a frame traces the world and spends it.
        Rtx::HistoryLoss mLoss = Rtx::HistoryLoss::None;

        /// Whether the frame being drawn was traced as one to show (`Rtx::FrameTraced::mShown`), until its
        /// present spends it.
        bool mShown = true;

        /// What the last crossing held the game for, until the next traced frame's report says so.
        std::optional<Rtx::CrossingHold> mHeldAtCrossing;

        /// The worldspace the crash catcher was last told the player is in, so a load's every cell tells it once.
        ESM::RefId mWorldspace;

        /// The scene root this renderer made for the game, held from `createSceneRoot` until
        /// `onAttachWorld` hangs it under the world root.
        osg::ref_ptr<osg::Group> mSceneRoot;

        /// The world root the game hangs its debug nodes on, and the walk that reads them off it
        /// into the frame's lines. Borrowed: the world outlives this, and `onDetachWorld` lets go.
        osg::Group* mWorldRoot = nullptr;
        DebugWalk mDebugWalk;

        /// What the last walk found, and what a second walk added. Kept because a report is written
        /// at the end of a stop and the walks are over by then.
        WalkReport mWalked;

        /// Where this frame began and ended inside this renderer, what it presented, and the frame rate the
        /// window's title says.
        FrameTimer mTimer;

        /// The frames the game drew unpaused, whole as `mTimer` measures them, since the last cut and
        /// over the session: what the log says of how the session ran, at each cut and at its end.
        Rtx::FrameTimeHistogram mStretchTimes;
        Rtx::FrameTimeHistogram mSessionTimes;

        /// What the last frame spent, which the next frame's arrival closes (`Rtx::FrameSpend::closedBy`).
        Rtx::FrameSpend mBehind;

        /// What `Rtx::FrameOptions::mSinceLast` and `Rtx::FrameOptions::mWorldSinceLast` are measured from.
        TraceClocks mTraceClocks;

        /// The run's word on whether the ground waits, where it says one — `RunSetup::mSettled` —
        /// which `configureResources` weighs against the frame clock's stated step.
        std::optional<bool> mSettled;

        /// What the run holds the game's resource caches to, where it says — `RunSetup::mCacheBudget` — which
        /// `configureResources` hands the resource system.
        std::optional<std::uint64_t> mCacheBudget;

        /// What a stepped run keeps in the caches kept by time — `RunSetup::mSteppedExpiry`.
        SteppedExpiry mSteppedExpiry = SteppedExpiry::Never;

        /// Whether a camera the builder refused has already been reported (`refuseEye`).
        bool mComplained = false;

        /// The headers the image manager is handed (`HeaderSources`), made with the resources, over the session's
        /// records (`mKeptSources`).
        std::unique_ptr<HeaderSources> mHeaderSources;

        /// Takes the header derivation back from the image manager it was handed to.
        struct TakesDerivationBack
        {
            void operator()(Resource::ImageManager* images) const noexcept;
            void operator()(Resource::SceneManager* scene) const noexcept;
        };

        /// **The image manager while it derives through this renderer** (`configureResources`), and so nothing for a
        /// start that ended before there were resources: a missing archive throws ahead of them, and the destructor
        /// reached for an image manager that was never handed, ending the fatal error box's start in a crash. Last,
        /// so it is taken back first: the image manager outlives this, and whatever loads a model has ended by then.
        std::unique_ptr<Resource::ImageManager, TakesDerivationBack> mDerivesHeaders;

        /// The scene manager while it derives models through this renderer, as `mDerivesHeaders` holds the image
        /// manager.
        std::unique_ptr<Resource::SceneManager, TakesDerivationBack> mDerivesModels;
    };
}
