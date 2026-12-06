#pragma once

#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_video.h>
#include <osg/Timer>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/misc/cstringview.hpp>
#include <components/misc/presentation.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/frame/upscale.hpp>
#include <components/sdlutil/graphicslistener.hpp>
#include <components/sdlutil/vsyncmode.hpp>
#include <components/settings/categories.hpp>
#include <components/vfs/pathutil.hpp>

#include "framepacer.hpp"
#include "framesaside.hpp"
#include "ground.hpp"
#include "rendermode.hpp"
#include "rendersupport.hpp"
#include "worldchange.hpp"

namespace osg
{
    class Camera;
    class Drawable;
    class FrameStamp;
    class Group;
    class Image;
    class Node;
    class Stats;
}

namespace osgUtil
{
    class IncrementalCompileOperation;
}

namespace MyGUI
{
    class ITexture;
}

namespace MyGUIPlatform
{
    class Platform;
}

namespace Loading
{
    class Listener;
}

namespace Misc
{
    class LoopClock;
}

namespace MWWorld
{
    class ESMStore;
}

namespace Resource
{
    class ResourceSystem;
}

namespace SceneUtil
{
    class AsyncScreenCaptureOperation;
    class UnrefQueue;
}

namespace MWWorld
{
    class CellStore;
    class Ptr;
}

namespace MWRender
{
    class MapOverlay;
    struct MapOverlaySpec;
    class OffscreenView;
    struct OffscreenViewSpec;
    class SubjectView;
    class PostProcessor;
    class RenderingManager;
    struct SceneFrame;

    /// What a renderer is given to exist, all of it known before the window is.
    struct RendererSpec
    {
        /// The host's clock: what time it is and how long the frame now open stands for, which outlives the renderer.
        /// The ray tracer stamps what it says, which is what makes a stated step a run that repeats.
        Misc::LoopClock& mClock;

        /// `[Video] framerate limit`, in frames a second, or nought for none: the launcher's, not offered while the
        /// game runs.
        float mFrameRateLimit = 0.0f;

        /// Where a renderer keeps what it compiled: regenerable, so the cache directory. The rasterizer compiles
        /// nothing it keeps.
        std::filesystem::path mCachePath{};

        /// Where the player's own local data is, and where the game's own files are: the folders a renderer
        /// looks in for a library the player installs beside the game, as an upscaler's runtime.
        std::filesystem::path mUserLocalData{};
        std::filesystem::path mGameFiles{};
    };

    class Renderer;

    /// A world attached to a renderer for as long as this stands: what `Renderer::attachWorld`
    /// hands back, and whose end is the detach, so a constructor that throws after the attach
    /// leaves nothing of the world wired into the renderer.
    class [[nodiscard]] WorldAttachment
    {
    public:
        WorldAttachment() = default;
        ~WorldAttachment() { reset(); }

        WorldAttachment(WorldAttachment&& other) noexcept;
        WorldAttachment& operator=(WorldAttachment&& other) noexcept;

        /// Detaches the world, where one is still attached.
        void reset();

    private:
        friend class Renderer;

        explicit WorldAttachment(Renderer& renderer)
            : mRenderer(&renderer)
        {
        }

        Renderer* mRenderer = nullptr;
    };

    /// One image of the world on the screen, and the window it goes in. Contexts, swapchains, render
    /// bins and acceleration structures belong to a renderer outright: an interface over them would
    /// be a mini-GL that Vulkan does not fit. Every member is a question the game asks; a pure
    /// virtual is one both renderers answer, a default an empty answer. The game is never handed a
    /// renderer's mechanism, since each caller would grow a null test that is a renderer test in
    /// disguise; the shader chain and the compile operation remain for upstream callers.
    ///
    /// The window's own moments — its size, the function keys — reach the renderer through
    /// `MWInput::RendererKeys`, the one `SDLUtil::GraphicsListener` `SDLUtil::InputWrapper` is handed, which
    /// tells the player of a key the renderer declines: a renderer is no listener of its own, so no route
    /// reaches it past that.
    class Renderer
    {
    public:
        virtual ~Renderer();

        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        /// The events of one frame are about to be read (`SDLUtil::GraphicsListener::beginEvents`).
        virtual void beginEvents() {}

        /// F1 to F12, as `index` nought to eleven (`SDLUtil::GraphicsListener::functionKey`): taken, or why this
        /// renderer declines the key, which the caller tells the player as it goes down. Empty where it takes it.
        [[nodiscard]] virtual std::string_view functionKey(std::int32_t index, SDLUtil::KeyChange change) = 0;

        /// The window's drawable size changed, in pixels (`SDLUtil::GraphicsListener::windowResized`).
        virtual void windowResized(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {}

        /// The resource system exists; keep it, and tell its scene manager what this renderer needs
        /// of every model it loads. Called once, before any model is loaded and before anything
        /// below asks for a picture, and the one place a renderer is handed the resource system: it
        /// outlives the renderer and never changes, so the base keeps it for both.
        void prepareResources(Resource::ResourceSystem& resources);

        /// The window the renderer made, for input and the GUI's scale.
        virtual SDL_Window* getWindow() const = 0;

        /// Where the frame lands in the window: the frame's size, which is the screen's size to
        /// everything that asks — the GUI, the projection, input, Lua — and the rectangle it is
        /// shown in.
        const Misc::Presentation& getPresentation() const { return mPresentation; }

        /// The ground of one worldspace and the distance over it, as this renderer draws them. A
        /// renderer that stands the ground itself hands back a `Terrain::World` that builds nothing,
        /// because chunks beside `Rtx::CellStreamer` would be built for nobody, inside
        /// `Scene::changeCellGrid`'s synchronous wait. Once per worldspace; everything the game says
        /// about the distance from then on is said to what this hands back.
        virtual std::unique_ptr<Ground> createGround(const GroundSpec& spec) = 0;

        /// The world's own events, as `RenderingManager` receives them: a cell comes and goes, an
        /// actor that makes ripples comes and goes, something splashes. The rasterizer's water
        /// listens; a renderer with no effect to hang on them hears nothing.
        virtual void addCell(const MWWorld::CellStore* cell) {}
        virtual void removeCell(const MWWorld::CellStore* cell) {}
        virtual void addWaterRippleEmitter(const MWWorld::Ptr& ptr) {}
        virtual void removeWaterRippleEmitter(const MWWorld::Ptr& ptr) {}
        virtual void emitWaterRipple(const Misc::WorldPosition& position) {}

        /// Brings `drawable`'s own vertices to the pose this frame shows before a ray cast on the CPU
        /// reads them: `SceneUtil::RigGeometry` and `MorphGeometry` pose that copy in a cull alone.
        /// Nothing for a renderer whose cull of the world posed it.
        virtual void poseForIntersection(osg::Drawable& drawable) {}

        /// What this renderer would like loaded before the first cell is: the rasterizer's sky and
        /// water meshes and textures.
        virtual void listAssetsToPreload(
            std::vector<VFS::Path::Normalized>& models, std::vector<VFS::Path::Normalized>& textures)
        {
        }

        /// A model the game's cell preloader loaded for a cell it expects the player to enter, told **on the preload
        /// worker**, once by each cell's preload that names it: what a renderer that stands a texture before a frame
        /// shows it reads ahead of the cell. Nothing for one that reads a model's textures as it draws it.
        virtual void notePreloaded(const osg::Node& model) {}

        /// How far from the eye ground is built, straight ahead: what the local map is a map of.
        /// Nought where the ground reaches no further than the cells the simulation has loaded.
        virtual float getGroundReach() const = 0;

        /// The node the game hangs the world under: the rasterizer's light manager, with the
        /// lighting method it draws with, or a plain group for a renderer that gathers lights on its
        /// own walk. The game names it, masks it and builds under it; it never asks which it got.
        virtual osg::ref_ptr<osg::Group> createSceneRoot() = 0;

        /// The world exists; build whatever goes between it and the screen. A second phase because
        /// the renderer is made before there is a world. Called from `RenderingManager`'s
        /// constructor, with no world attached. `world` is for what is built once off it; what
        /// changes per frame comes through `describeFrame` and never through this reference. The
        /// world stays attached while what this hands back stands.
        WorldAttachment attachWorld(RenderingManager& world, osg::Group& worldRoot, SceneUtil::UnrefQueue& released);

        /// Whatever the renderer wants culled and drawn, from the top — the rasterizer's
        /// post-processing group rather than the world's own root. Not the game's "Scene Root",
        /// which is what `createSceneRoot` made and hangs somewhere under this.
        void setTraversalRoot(osg::Group& root);

        /// The camera, the frame stamp and the stats, adopted from whichever renderer made them
        /// and read by the game whatever draws.
        osg::Camera& getCamera() const;
        osg::FrameStamp& getFrameStamp() const;
        osg::Stats& getStats() const;

        osg::Group& getTraversalRoot() const;

        /// What the eye sees, as the bits of `MWRender::VisMask` the game has switched on: the
        /// one vocabulary both renderers read, the rasterizer as its cull mask and the ray tracer
        /// as `describeView`. Kept here, so a screen that covers the world (`showWorld`) parks the
        /// rasterizer's camera without the game's answer moving.
        void setViewMask(std::uint32_t mask);
        std::uint32_t getViewMask() const { return mViewMask; }

        /// Whether the world is being shown at all; the interface is drawn either way. A loading
        /// screen and the main menu's cover say no, and want nothing animating behind them. Said as
        /// intent, because the rasterizer answers it with its cull masks and the ray tracer by not
        /// walking the scene.
        void showWorld(bool shown);
        bool isWorldShown() const { return mWorldShown; }

        /// A render mode this renderer owns, turned off and back on, and which it now is.
        /// `Render_Scene` is the `tws` console command, a second reason apart from `showWorld`: a
        /// loading screen that ends while `tws` is off must not bring the world back, and a world
        /// `tws` hides is still updated. The game keeps the modes that are its own nodes and the water.
        bool toggleRenderMode(RenderMode mode);
        bool isWorldToggled() const { return mWorldToggled; }

        /// What the eye sees while the world is shown: the view mask, less `sToggleWorldMask`
        /// where `tws` hides the world. The sky, the water, the player and the effects stay, and
        /// both renderers draw them. Only the eye's: a map tile and the doll keep their own masks.
        std::uint32_t worldViewMask() const;

        /// The shader chain over the frame, or null where this renderer has none. Owned here,
        /// because what happens between the scene and the screen is the whole of what a renderer is
        /// for. Its readers are the chain's own window (`PostProcessorHud`), the key that opens it,
        /// the `openmw.postprocessing` package every renderer owes a script, and the rasterizer's
        /// screenshot — each an upstream caller that tests null once. What a script asks of a
        /// renderer itself goes through the three members below and never through this.
        virtual PostProcessor* getPostProcessor() { return nullptr; }

        /// Recompiles every shader this renderer draws with, from source: the debug package's
        /// `triggerShaderReload`. Answers why it does not where it cannot, empty where it did.
        [[nodiscard]] virtual std::string_view reloadShaders() = 0;

        /// Whether a shader edited on disk is recompiled as it changes, `setShaderHotReloadEnabled`.
        /// Answers why it does not where it cannot, empty where it took it.
        [[nodiscard]] virtual std::string_view setLiveShaderReload(bool enabled) = 0;

        /// The scripts were reset, so nothing a script asked of this renderer holds: the rasterizer
        /// drops the techniques scripts enabled. From `LuaManager::clear`.
        virtual void forgetScriptState() {}

        /// Holds the game in the frame-rate limit until the next frame may begin, and says how long
        /// the last one stood for on the wall. Once per loop, before input is read, because what is
        /// read after this is what the frame shows. Answers the limit's own length for a frame it
        /// slept for.
        std::chrono::steady_clock::duration awaitFrame();

        /// Opens the game loop's next frame: held by `awaitFrame`, and the clock moved on by what
        /// the wall says it stood for, or by the stated step. Answers the step. The one writer of
        /// the clock, with `openNestedFrame`, so the two kinds of frame cannot move it by two rules.
        double openFrame();

        /// Opens a frame the game's loop is not running — a loading screen's, a message box's, a
        /// video's — as the loop opens its own: held by `awaitFrame`, and a wall clock moved on by
        /// what it stood for. Answers how long it stands for, which a nested loop steps its
        /// interface by: nought under a stated step, whose clock counts the loop's frames alone and
        /// holds for this one, so that whatever reads the clock's step inside the frame reads the
        /// same nought.
        float openNestedFrame();

        /// The spec's frame-rate limit (`RendererSpec::mFrameRateLimit`): what the loading screen holds
        /// its own rate under. The main menu's video paces a thread of its own by the environment's
        /// copy, as upstream's does.
        float getFrameRateLimit() const { return mPacer.getFrameRateLimit(); }

        /// Stamps the next frame. Simulation time stops when the game is paused; reference time
        /// does not.
        virtual void advance(double simulationTime) = 0;

        /// The scene graph's event queue, which a renderer that adopted none has nothing in:
        /// everything the game acts on came through `SDLUtil::InputWrapper` and MyGUI before this.
        virtual void eventTraversal() {}

        virtual void updateTraversal() = 0;

        /// What the world settled on this frame, once per frame from the main loop, between the
        /// event and the update traversal: after the first because a window resize lands there and
        /// the eye's numbers follow it, before the second because the rasterizer's uniforms are
        /// update callbacks that read what they were last told. The same frame comes back to
        /// `renderFrame`. The default is the ray tracer's answer, which reads the frame when it draws.
        virtual void describeFrame(const SceneFrame& frame) {}

        /// The world, and the GUI over it. Once per frame, from the main loop, after the update
        /// traversal, with the frame `describeFrame` was handed: drawn by `drawFrame`, with what the
        /// wall spent aside since the last one.
        void renderFrame(const SceneFrame& frame);

        /// The eye did not travel here: a change of worldspace, a teleport inside one, a time
        /// skip — the game's own, `World::advanceTime` past its frame's step, which a rest, a wait,
        /// travel, training and jail make. What the last frame showed is not what this one is a
        /// step from, which a renderer reconstructing across frames needs telling and a rasterizer
        /// does not. Only the simulation knows, because a cell load looks like a step from below
        /// the seam. A script's write to the clock (`set GameHour`) is a skip where it moves the hour
        /// a quarter of an hour past the frame's step (`MWWorld::HourWatch`); one that holds the
        /// hour, as a clock script does on every frame, or passes a minute, is not.
        virtual void notifyCut() {}

        /// The worldspace changed, which is one kind of cut and the one kind that ends what a
        /// renderer keeps of the world itself: the rasterizer's water lets go of its ripples here,
        /// and on no other cut. **Told in place of `notifyCut`**, which it holds: a renderer that
        /// keeps histories across a cut loses them here as surely, so one that overrides only
        /// `notifyCut` hears it here too.
        virtual void notifyWorldspaceChanged() { notifyCut(); }

        /// A picture made somewhere other than the eye, for the GUI to show. What goes in the
        /// picture arrives in the spec; how it is drawn is the renderer's, which hands back a
        /// `MyGUI::ITexture` so nothing above this line knows which. Two calls for the two kinds:
        /// a tile of the world, whose spec names the world's own scene, and a subject the game
        /// assembled for the picture — the inventory doll, the race preview — which is also
        /// resized, rebuilt and picked at.
        virtual std::unique_ptr<OffscreenView> createWorldView(const OffscreenViewSpec& spec) = 0;
        virtual std::unique_ptr<SubjectView> createSubjectView(const OffscreenViewSpec& spec) = 0;

        /// The world map's overlay, the picture the explored cells are painted into: how a tile
        /// gets into it is the renderer's — a camera's blit, or a composite in main memory — and
        /// `GlobalMap` asks the same of both. Once, when the map window is made.
        virtual std::unique_ptr<MapOverlay> createMapOverlay(const MapOverlaySpec& spec) = 0;

        /// The frame the player was last looking at, held still for the GUI, and taken again from
        /// the next frame drawn every time this is called. Whatever the renderer already has rather
        /// than a copy read back to main memory on the frame a load begins. The bottom row of the
        /// picture is texel row nought, as `createWorldView` promises and `LoadingScreen`
        /// inverts V for; a renderer whose frame arrives the other way up owes the flip here.
        virtual MyGUI::ITexture& freezeFrame() = 0;

        /// The GUI with no world behind it: the loading screen, a modal message box, a video and
        /// the screenshot all draw a frame from inside another one, and none has a world to
        /// describe.
        virtual void renderGui() = 0;

        /// A whole frame of the GUI alone, from inside another frame: the three traversals and then
        /// the advance, in that order, so that the frame number is right for the frame the caller
        /// is in the middle of — see `Engine::go`, which advances first and draws after.
        void renderGuiFrame();

        /// The same frame where the window is hidden: nothing drawn, a short rest in place of the
        /// draw so the loop does not spin, and the advance a drawn one ends with, so the frame
        /// number moves as it would.
        void skipGuiFrame();

        /// A loading screen has come up, and draws frames of its own through `renderLoadingFrame`
        /// until `endLoading`. The rasterizer hands its compiler the whole of every such frame and
        /// stops recomputing the scene's bound behind the screen; a renderer that compiles nothing
        /// on the frame has nothing to change.
        virtual void beginLoading() {}
        virtual void endLoading() {}

        /// Holds the game on the loading screen until whatever this renderer draws the world with is
        /// compiled, and whatever it derives from `store`'s content is prepared, telling `listener` the
        /// step and how far it has come. Each report draws a frame of the screen, which is what keeps the
        /// window answering and the crash catcher's heartbeat going. Once, at start, inside the loading
        /// screen the content is read under, handed the content rather than reaching for it. The
        /// rasterizer compiles as it draws and has nothing to wait for.
        virtual void prepareContent(const MWWorld::ESMStore& store, Loading::Listener& listener) {}

        /// **Holds the game until the world around `changed.mPosition` stands whole**, where the cells changed: what a
        /// frame would show of it stands, so nothing pops in after the change — the cells the game stands for itself,
        /// the distance streaming in behind, unless the run holds the whole reach. `frame` is the world as it stands,
        /// still. It waits under `listener`'s screen only where it has to wait at all, and a crossing whose band
        /// already stands returns with no frame. The rasterizer draws what the graph holds and waits on nothing.
        virtual void standWhole(const SceneFrame& frame, const WorldChanged& changed, Loading::Listener& listener) {}

        /// One frame of the loading screen, at the rate the screen is drawn at, opened as
        /// `openNestedFrame` opens one.
        void renderLoadingFrame(double targetFrameRate);

        /// The frame without the GUI, into an image. The screenshot console command and the save
        /// thumbnails. The rasterizer draws a frame for it and blocks until it has; the ray tracer
        /// reads the last picture it traced, which is this frame's world wherever the world is
        /// shown, `tws` included. Under a cover the two differ: the rasterizer's frame has no world
        /// in it, and the ray tracer's is the last world it showed.
        virtual void capture(osg::Image& image, std::int32_t width, std::int32_t height) = 0;

        /// The screenshot key, which writes a file rather than handing back an image, through the
        /// writer `Engine` handed over.
        virtual void saveScreenshot() = 0;

        /// The writer both renderers hand a captured frame to: `Engine`'s, which stops it and lets it go before the
        /// renderer, so nothing of the renderer's teardown may write. Handed over after construction, where upstream
        /// built it.
        void setScreenshotWriter(SceneUtil::AsyncScreenCaptureOperation& writer);

        /// Between these two nothing is reading the scene graph, so it can be mutated. A renderer
        /// that draws on the calling thread has nothing to hold still.
        virtual void suspendDraw() {}
        virtual void resumeDraw() {}

        /// The operation an OSG loader compiles through, or null. Kept on the seam for one upstream
        /// caller, `MWWorld::Scene`, which takes it off the scene manager around a load and hands
        /// it back after; what the loading screen wants of it is asked through `beginLoading`.
        virtual osgUtil::IncrementalCompileOperation* getCompileOperation() const { return nullptr; }

        virtual void setVSync(SDLUtil::VSyncMode mode) = 0;

        /// Waits until what was presented stands no deeper ahead of the screen than the renderer
        /// holds it to, before a frame's input (`awaitFrame`). Nothing where the renderer leaves the
        /// queue to its window system, as the rasterizer leaves it to OSG's.
        virtual void awaitPresented() {}

        /// What this renderer honours, and why it declines the rest. Asked wherever the game would
        /// otherwise branch on which renderer it has: the console, Lua, the changed settings.
        virtual const RenderSupport& support() const = 0;

        /// The upscalers the settings window offers under this renderer: the ones its device can
        /// run (`Rtx::offeredUpscalers`), in the menu's order. Asked of the renderer and not of the
        /// system's adapters, which name a card this renderer may not draw on.
        virtual std::span<const Rtx::UpscalerChoice> getUpscalers() const = 0;

        /// Settings the player changed in the menu, as `Settings::Manager` reports them, of which
        /// the renderer is handed the ones its `support` honours.
        void processChangedSettings(const Settings::CategorySettingVector& changed);

        /// The origin the per-frame profiler measures from, so its spans land on the same axis as
        /// the renderer's own counters.
        virtual osg::Timer_t getStartTick() const = 0;

        /// MyGUI's backend, a second implementation of MyGUI's own interface. Called at the main
        /// menu, before there is a world, off the resource system `prepareResources` kept. Where
        /// the interface goes in the graph, if it goes anywhere, is the renderer's to decide.
        virtual std::unique_ptr<MyGUIPlatform::Platform> createGuiPlatform(
            float scalingFactor, VFS::Path::NormalizedView resourcePath, const std::filesystem::path& logPath) = 0;

    protected:
        /// Paced by the spec's clock and limit from the start. Out of line with the destructor, so a subclass needs
        /// none of what the handles point at.
        explicit Renderer(const RendererSpec& spec);

        /// `attachWorld`'s hook. A throw attaches nothing. `released` is the queue the game releases
        /// its own objects through, off the frame thread, which a renderer that lets go of what the
        /// world made hands it to as well.
        virtual void onAttachWorld(RenderingManager& world, osg::Group& worldRoot, SceneUtil::UnrefQueue& released) = 0;

        /// The world is going, so anything of it a renderer reads from a thread of its own is let go
        /// of first. Once for each `onAttachWorld` that returned.
        virtual void onDetachWorld() {}

        /// Taken from whatever made them, once, before anything asks.
        void adopt(osg::Camera& camera, osg::FrameStamp& frameStamp, osg::Stats& stats);

        /// Parents the root where this renderer's traversals start from: the viewer's scene data,
        /// or the camera the ray tracer walks from.
        virtual void adoptTraversalRoot(osg::Group& root) = 0;

        /// `renderFrame`'s hook: the world and the GUI over it, and what the wall spent since the last one on frames
        /// that drew no world, which a renderer timing its frames takes out of the game's update and the rest
        /// ignore.
        virtual void drawFrame(const SceneFrame& frame, const AsideSpan& aside) = 0;

        /// `prepareResources`'s hook, with the resource system already kept and the companion-map
        /// switches already set. The rasterizer sets how many textures a shader may sample and the
        /// switches its shader visitor reads; the ray tracer turns that visitor off, because it
        /// compiles no GLSL and reads a model's state as the loader left it.
        virtual void configureResources(Resource::ResourceSystem& resources) = 0;

        /// What `prepareResources` kept, for a subclass that resolves a picture, a GUI or a preload
        /// through it. Asserts that it has.
        Resource::ResourceSystem& getResources() const;

        /// The spec's clock (`RendererSpec::mClock`).
        const Misc::LoopClock& getLoopClock() const { return mPacer.getClock(); }

        /// How long the last `awaitFrame` held the game in the limiter.
        std::chrono::steady_clock::duration getLastHold() const { return mPacer.getLastHold(); }

        /// The view mask has changed; put `getViewMask()` where this renderer reads it from.
        virtual void applyViewMask() = 0;

        /// The window is `drawable` pixels: said once the window exists, and again each time its
        /// size changes.
        void presentIn(const osg::Vec2i& drawable);

        /// `getPresentation()` has changed; size what draws the frame and what shows it. Nothing for
        /// a renderer whose next frame sizes itself to the presentation.
        virtual void applyPresentation() {}

        /// The frame stays the window's size whatever the settings ask: for a renderer that cannot
        /// show its frame scaled, the rasterizer under stereo, whose eyes split the window.
        void presentAtNative() { mNative = true; }

        /// The frames this renderer draws, which `presentIn` holds every frame inside: said before
        /// the first `presentIn`, for a renderer that cannot draw every frame a setting can ask.
        void boundFrame(const Misc::FrameBounds& bounds) { mFrameBounds = bounds; }

        /// `isWorldShown` or `isWorldToggled` has changed; put both where this renderer reads
        /// them from.
        virtual void applyWorldShown() = 0;

        /// A render mode other than `Render_Scene`, which the seam answers itself.
        virtual bool toggleOwnRenderMode(RenderMode mode) { return false; }

        /// The changed settings the renderer honours, out of `processChangedSettings`.
        virtual void applyChangedSettings(const Settings::CategorySettingVector& honoured) {}

        /// What `renderLoadingFrame` says before it draws: how long the frame stands for, which is
        /// what the rasterizer's compiler is given to spend on what a loader handed over.
        virtual void applyLoadingBudget(double targetFrameRate) {}

        SceneUtil::AsyncScreenCaptureOperation& getScreenshotWriter() const;

    private:
        friend class WorldAttachment;

        /// What a `WorldAttachment` ends with.
        void detachWorld();

        Resource::ResourceSystem* mResources = nullptr;
        /// The frame-rate limit, the host's clock and what stood aside between two frames of the world.
        FramePacer mPacer;
        /// Borrowed from `Engine`, which stops it and lets it go before the renderer: held here, it was the work
        /// queue's last holder, and its threads joined after the ray tracer's members were gone.
        SceneUtil::AsyncScreenCaptureOperation* mScreenshotWriter = nullptr;
        osg::ref_ptr<osg::Camera> mCamera;
        osg::ref_ptr<osg::FrameStamp> mFrameStamp;
        osg::ref_ptr<osg::Stats> mStats;
        osg::ref_ptr<osg::Group> mTraversalRoot;
        std::uint32_t mViewMask = ~0u;
        Misc::Presentation mPresentation;
        Misc::FrameBounds mFrameBounds;

        /// Whether a frame asked outside `mFrameBounds` was said in the log, which is said once.
        bool mToldBounded = false;
        bool mNative = false;

        /// False behind a loading screen and the main menu's cover, where nothing updates.
        bool mWorldShown = true;

        /// False while `tws` is off, where the world updates and is not drawn.
        bool mWorldToggled = true;

        /// Whether a `WorldAttachment` this handed out still stands: a second attach would build
        /// the world's front twice and give the first back never.
        bool mWorldAttached = false;
    };

    /// The two renderers every build holds. The game starts the ray tracer alone (`startRenderer`);
    /// the OpenGL renderer stays, built and unstarted, so upstream's code merges as it stands.
    enum class RendererKind
    {
        OpenGl,
        RayTraced,
    };

    /// The kind as the log and a crash report name it.
    std::string_view nameOf(RendererKind kind);

    /// The game window's title, which the ray tracer's frame timer writes its figures after: the fork's name, apart
    /// from an upstream OpenMW's, as the C string a window takes.
    inline constexpr Misc::CStringView sWindowTitle = "OpenMW RTX";

    /// The game's own choice. A host with a renderer of its own — the harness, with its run —
    /// makes it itself, as the engine's host (`OMW::EngineHost::createRenderer`).
    std::unique_ptr<Renderer> createRenderer(RendererKind kind, const RendererSpec& spec);

    /// The window a renderer draws into, as the video settings ask for it: hidden, on the display
    /// `[Video] screen` names and in its window mode, or null with SDL's error to read. Windowed, it
    /// is `[Video] window width/height` in the desktop's unit, or `pixels` where a run states its
    /// window in pixels. Hidden, because a mode is applied once a window exists: the window's
    /// density, which a size in pixels needs, is only known then. `surfaceFlag` names what is drawn
    /// into the surface: `SDL_WINDOW_OPENGL` for the rasterizer.
    SDL_Window* openWindow(SDL_WindowFlags surfaceFlag, std::optional<osg::Vec2i> pixels);

}
