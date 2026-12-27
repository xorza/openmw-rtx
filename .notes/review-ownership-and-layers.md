# Review: ownership, calls and layers of the ray tracer

Scope: `components/rtx`, `components/rtxvulkan`, `components/myguirtx`, `components/contentstore`,
`components/platform`, `apps/openmw/mwrender` (the seam and `rtx/`), `apps/rtxtool`. Read on 2026-12-27 at `3e74b34e23`;
no code was changed.

What the graphs were read from: every `#include` of the tree, and the undefined and defined symbols of the debug
flavour's objects, two days older than the commit.

# 1. Proposal

## What is already right

- **No header includes itself through others**, and no library of the fork reaches a later one by symbol: a real link of
  `openmw-rtxtool` under `--warn-backrefs` names ten back references, all inside OpenSceneGraph's own libraries.
- **Ownership is a tree** from `Engine` down. No `std::shared_ptr` holds state of the fork's; the three uses are
  verdicts below. What breaks the tree is borrowed references that point sideways or up.
- **`SceneDesc`, `Residency`, `TraceChain`, `ContentPreprocessor`** take what they need at the call. They stay as they
  are.

## Root causes

1. **`Device` is handed to its own parts.** The clock, the graveyard, the allocator, the pool and the diagnostics are
   each made with `*this` and call back into it, so 21 files across all four `device/` folders and `device.cpp` form one
   link cycle. The tree test passes because the calls go through forward declarations and free functions
   (`vulkanHandleOf`, `buryHandle`, `buryMemory`) declared low and defined high.
2. **The layers are a list, written three times, and only a text test holds them.** CMake chains the core's twelve
   libraries in a line, `sFolderOrders` repeats the order, and so does the table in `docs/architecture.md`. The list
   permits what no layer needs: `environment` may use `renderer`, `view` may use `prepare`, `frame` may use
   `preprocess`. `components/rtx/CMakeLists.txt` says a file that reaches a later layer fails to link. **It does not**:
   a toy of two such libraries links without a word under the project's lld, and fails only under GNU ld.
3. **Some boundaries have no library.** The backend's thirteen folders are one library that links the whole core, where
   the test lets it reach `renderer` at most. `mwrender/rtx` is compiled into the game, which it depends on and which
   depends on it. The harness's "engine-free" library includes four of its headers.
4. **The settings' vocabulary stands above the settings.** `components/settings` includes `rtx/frame/upscale.hpp` and
   `rtx/shaders/gbuffer.h`, and every `openmw-rtx-*` library links `openmw-components`, which holds `settings`.
5. **A parent folder holds both what its subfolders stand on and what is made of them.** `mirror/` and `preprocess/`
   each include their subfolders and are included by them; the test exempts a nested folder as "part of" its parent.
6. **Two top-level owners do several jobs.** `RtxRenderer` is the seam, the composition root, the frame's driver, the
   settings' applier, the session's statistics and the eye's reader. `WorldMirror` lends its `WalkContext` to four of
   its siblings.

## Target: libraries

One library a folder, each naming the libraries it includes from, and no others. A line reads "folder: depends on".
Every edge below is in the include graph today or follows from a cut named under it; the graph has no cycle.

```
CORE  components/rtx/                                        library openmw-rtx-<folder, / as ->
shaders                 (OpenSceneGraph's headers)
common                  shaders  (openmw-crash-notes, smhasher; never openmw-components)
options                 common                               <- openmw-components links this one and shaders
containers              common
threads                 common  (openmw-components)
image                   common options shaders
scene                   common containers image shaders threads
frame                   common options scene shaders
world                   common image options scene shaders
residency               common containers image scene shaders
preprocess/passkit      containers image options
preprocess/shape        containers preprocess/passkit scene shaders
preprocess/texture      common image preprocess/passkit shaders
preprocess              common containers image preprocess/{passkit,shape,texture} residency
renderer                common containers frame image options residency scene shaders world
mirror/reading          common containers frame image options preprocess preprocess/{passkit,shape} scene shaders
mirror/templates        common containers mirror/reading preprocess scene
mirror/walk             common containers frame image mirror/reading preprocess scene shaders threads
mirror/cells/read       common containers image mirror/{reading,templates} preprocess/passkit scene shaders
mirror/cells/supply     containers mirror/cells/read mirror/templates threads
mirror/cells            common containers frame image mirror/{reading,templates,walk} mirror/cells/{read,supply}
                        preprocess scene shaders threads
prepare                 common containers image mirror/{reading,templates} preprocess preprocess/{passkit,texture}
environment             common image mirror/reading preprocess scene shaders world
view                    frame image mirror/{reading,walk} renderer residency scene shaders
tables                  common shaders  (openmw-platform-io)

BACKEND  components/rtxvulkan/                               library openmw-rtx-vulkan-<folder>
spirv                   core common                          (openmw-rtx-spirv, as today)
device/bringup          core common image options renderer shaders
device/lifetime         device/bringup; core containers image threads
device/memory           device/{bringup,lifetime}; core common containers image renderer shaders threads
device/queue            device/{bringup,lifetime,memory}; core common containers renderer threads
device/diagnostics      device/{bringup,lifetime,memory}; core common renderer
device                  all five above; core common
pipeline                device device/*  spirv; core common
frame                   device/*  pipeline; core frame options renderer shaders
texture                 device device/*  pipeline; core common containers image renderer residency scene shaders
scene                   device device/*  pipeline texture; core common containers image renderer residency scene shaders
denoise                 device/*  frame pipeline; core frame options renderer shaders
trace                   device device/*  denoise frame pipeline scene spirv texture; core common frame options renderer
                        scene shaders threads world
upscale                 device device/*  frame pipeline; core common image options renderer shaders  (dlss)
present                 device device/*; core common renderer
display                 device device/*  frame pipeline present scene trace; core frame renderer shaders world
gui                     device device/*  pipeline present; core common containers renderer scene
(root) openmw-rtx-vulkan   every folder above, privately; core renderer publicly

HOST SIDE
components/myguirtx     core common image options renderer scene
apps/openmw/mwrender/rtx/run      core common frame mirror/{reading,cells/read} options preprocess/passkit renderer
                                  residency shaders world; openmw-rtx-vulkan
apps/openmw/mwrender/rtx/world    run; core as today; openmw-lib's headers
apps/openmw/mwrender/rtx/content  world; core as today; openmw-lib's headers
apps/openmw/mwrender/rtx/view     world myguirtx; core as today; openmw-lib's headers
apps/openmw/mwrender/rtx/frame    core common renderer; openmw-lib's headers
apps/openmw/mwrender/rtx (root)   run world content view frame; openmw-lib's headers
apps/rtxtool/instruments          core common containers image options renderer scene shaders
apps/rtxtool/model                instruments run; core as today
apps/rtxtool/pictures             model instruments; core frame image shaders
apps/rtxtool/line                 pictures model instruments run; openmw-rtx-vulkan openmw-rtx-spirv
apps/rtxtool/window               model instruments run; core renderer
apps/rtxtool/hosted, main         everything above, mwrender/rtx and openmw-lib (the executable alone)
```

`mwrender/rtx/run` and the harness's first five folders are libraries the tests link with no engine. The other
`mwrender/rtx` folders are one library, `openmw-rtx-game`, since each reads the game's headers and is linked only where
the game is; the include table still holds them apart.

**Cuts that make it so**, each the edge against the layering:

| edge today | where | cut |
|---|---|---|
| core `mirror` → `mirror/cells` | `sceneextractor.cpp:661,734,768` (`CellStreamer&`) | the walk is opened and closed by `WorldMirror`, which collects the ring between (Calls, below) |
| `mirror/templates` → material resolver | `templatewalk.cpp:116,131,276,278`, `modelmaterials.hpp:25`, `preparedmodel.hpp:63` | `MaterialReading`, `readShading` (today's `read`) and `chainOf` move to `mirror/reading/materialreading.{hpp,cpp}` |
| `preprocess` ↔ `renderer/residency` | `residency.cpp:18`, `texturehands.hpp` | `texturefeed.hpp` moves to `residency/`; the include of `texturehands.hpp` names nothing of it and goes |
| `tables` → `frame`, `world` | `bluenoisemaker.cpp:13`, `fognoisemaker.cpp:14` | the tables' extents move to `common/tableshapes.hpp`; the `extern` arrays stay in `frame`, `world` |
| `spirv` → `renderer` | `shaderset.hpp` | moves to `common/` |
| every `device/` part → `Device` | see root cause 1 | `LogicalDevice` (below) |
| game ↔ `mwrender/rtx` | `engine.cpp:721`, `createrenderer.cpp` | the renderer is made by the engine's host (upstream, approved) |
| `settings` ↔ `rtx` | `settings.hpp:16`, `settingvalue.hpp:18`, `categories/rtx.hpp:5` | `options` stands below `openmw-components` (upstream, approved) |
| harness library → `mwrender/rtx` root | `model/benchrun.hpp:377`, `model/premises.hpp:49`, `framed.hpp:133` | `RunSetup` moves out of `rtxrun.hpp` into `run/runsetup.hpp` |
| `scene/uvdensity` ↔ `mesh` | `uvdensity.cpp:9` | the include names nothing of `mesh.hpp` and goes |
| `trace/` four files | `traceinputs.hpp:52,62` | `TraceBind`, `TraceLayouts` get `tracelayouts.hpp`, which is all `tracekernels.hpp` needs |
| `rtxtool/model` four files | `expectations.cpp:9`, `finding.hpp` | what a `FindingKind` is called and does moves to `findingkind.{hpp,cpp}` |
| `rtxtool/model` `blockfile` ↔ `place` | `blockfile.cpp:322` | `readPlace` becomes a free function of `place.hpp` |

Kept, each a type and its own satellite: `queue/{batch,commands}`, `myguirtx/{additivelayer,rendermanager}`,
`platform/{glibctext,heap}`, `{linuxtext,process}`, `{wholefile,wholefilesystem}`. Upstream's cycles in `mwrender`,
`resource` and `sceneutil` are not the fork's to cut.

## Target: data structures

### `components/rtxvulkan/device/`

```cpp
// bringup/lossreporter.hpp
/// Says what a lost or a stalled device was doing. Implemented by what owns the clock, the memory and the markers.
class LossReporter
{
public:
    virtual std::string describeLoss() const = 0;
    virtual std::string describeStall() const = 0;
protected:
    ~LossReporter() = default;
};

// bringup/logicaldevice.{hpp,cpp}
/// The `VkDevice`, its one queue, and what was enabled on it. Knows nothing made on it.
class LogicalDevice
{
public:
    /// What `Device`'s constructor does today up to the entry points it loads for others.
    LogicalDevice(const Instance& instance, PhysicalDevice&& physicalDevice, const DeviceReport& report);
    LogicalDevice(const LogicalDevice&) = delete;
    LogicalDevice& operator=(const LogicalDevice&) = delete;

    VkDevice getHandle() const;
    VkQueue getQueue() const;
    std::uint32_t getQueueFamily() const;
    const PhysicalDevice& getPhysicalDevice() const;
    VkInstance getInstanceHandle() const;
    ValidationLog* getValidationLog() const;
    bool has(DeviceOption option) const;          // for hasPresentFences, hasPresentWait and the constructor's locals
    bool watchesSubmits() const;
    bool namesObjects() const;
    template <class Handle> void setName(Handle handle, std::string_view name) const;
    void beginLabel(VkCommandBuffer commands, const char* name) const;
    void endLabel(VkCommandBuffer commands) const;

    std::string describeLoss() const;             // the reporter's words, or that the device was still being made
    std::string describeStall() const;

    /// Who answers `describeLoss` for as long as this stands. One at a time, asserted.
    class Reporting
    {
    public:
        Reporting(LogicalDevice& device, const LossReporter& reporter);
        ~Reporting();
        Reporting(const Reporting&) = delete;
        Reporting& operator=(const Reporting&) = delete;
    private:
        LogicalDevice& mDevice;
    };
private:
    PhysicalDevice mPhysicalDevice;
    VkInstance mInstance = VK_NULL_HANDLE;
    ValidationLog* mValidationLog = nullptr;
    Root<VkDevice, vkDestroyDevice> mHandle;
    VkQueue mQueue = VK_NULL_HANDLE;
    std::array<bool, sDeviceOptions> mTaken{};
    // the three debug-utils entry points and mWatchesSubmits, as in `Device` today
    std::atomic<const LossReporter*> mReporter = nullptr;   // a worker's failed call reads it
};

// bringup/result.hpp: checkVk, checkVkWait, awaitVk and enumerateVk take `const LogicalDevice&`.
// bringup/handled.hpp: Handled, EndedWith, EndedAlone, Entry, Immediate, Root, out of owned.hpp unchanged.
```

Invariant: a `LogicalDevice` outlives everything made on it, which `Device`'s member order enforces.

```cpp
// lifetime/timeline.hpp: Timeline(const LogicalDevice&), otherwise as today.

// lifetime/graveyard.hpp
using EndHandle = void (*)(VkDevice device, std::uint64_t handle);
/// Vulkan handles a submit may still read. Handles alone: it names no memory and no owner of any.
class Graveyard
{
public:
    Graveyard(const LogicalDevice& device, const Timeline& timeline);
    const LogicalDevice& getDevice() const;
    void bury(EndHandle end, std::uint64_t handle);   // any thread
    void collect();                                   // the device's thread
    void collectIdle();
private:
    const LogicalDevice& mDevice;
    const Timeline& mTimeline;
    mutable std::mutex mLock;
    Retiring<BuriedHandle> mHeld;
};

// lifetime/owned.hpp
/// Ends a handle through a graveyard: `Buried` holds `Graveyard*` where it held `const Device*`.
template <class Handle, auto& Destroy>
struct Buried { Buried(Graveyard& graveyard); /* parent, check, end as today */ };
template <class Handle, auto& Destroy> using Owned = Handled<Handle, Buried<Handle, Destroy>>;

// lifetime/readstamp.hpp
class ReadStamp
{
public:
    void nameFor(std::uint64_t value) const;
    std::uint64_t getNamedUntil() const;
    std::uint64_t newestMade(const Timeline& timeline) const;   // public: what a wait waits for
    bool isIdle(const Timeline& timeline) const;                // `waitIdle` goes to the queue
};

// memory/memory.hpp
class MemoryAllocator
{
public:
    MemoryAllocator(const LogicalDevice& device, const Timeline& timeline, MemoryExtensions extensions);
    void collect();        // gives back the ranges whose submits have run
    void collectIdle();
    // take, takeBlock, giveBlock, the budget's figures and reportHeaps as today
private:
    std::mutex mBuriedLock;
    Retiring<DeviceMemory> mBuried;   // in place of the graveyard's variant; `buryMemory` and `friend Graveyard` go
};
// Buffer, Image, ImageArena, DescriptorSets, AccelerationStructure are made with `DeviceMakers`:
/// What a resource is made with: where its handles wait and where its memory comes from.
struct DeviceMakers { Graveyard& mGraveyard; MemoryAllocator& mMemory; };

// queue/commands.hpp
class CommandPool
{
public:
    CommandPool(DeviceMakers makers, Timeline& timeline);
    void waitFor(std::uint64_t value, const char* what);                 // from Device
    void waitIdle();                                                     // from Device
    void awaitRead(const ReadStamp& stamp, const char* what);            // from ReadStamp and Buffer
    void collectIdle();                                                  // from Device
    // submitAndWait, lend, begin, the submits, the staging and the traffic as today; `Key` goes
private:
    void collect();   // graveyard, then memory, then its own command buffers: every wait ends here
};

// diagnostics/: PipelineReport(const LogicalDevice&, folder); FaultReport and NotFiniteCensus(DeviceMakers, ...);
//   ZoneCounters(const LogicalDevice&); GpuTimer(DeviceMakers, const ZoneCounters*, FaultReport&).

// device/device.{hpp,cpp}   (moves out of bringup/)
/// Owns the parts in the order they are made. No part names it; the passes above take it as they do today.
class Device final : private LossReporter
{
public:
    Device(const Instance& instance, PhysicalDevice&& physicalDevice, const ShaderSet& shaders,
        const PipelineCacheSpec& cache, const DeviceReport& report);
    ~Device();
    const LogicalDevice& getLogical() const;
    DeviceMakers getMakers() const;
    Timeline& getTimeline() const;
    CommandPool& getPool() const;
    // getMemory, getBudget, getContent, getShaders, getCensus, getZoneCounters, getPipelineReport, getFaults,
    // getPipelineCache, savePipelineCache as today; waits, names and labels go to the pool and the logical device
private:
    LogicalDevice mLogical;
    ShaderSet mShaders;
    PipelineCache mPipelineCache;
    Timeline mTimeline;
    Graveyard mGraveyard;
    MemoryAllocator mMemory;
    MemoryBudget mBudget;
    CommandPool mPool;
    PipelineReport mPipelineReport;
    ContentArena mContent;
    FaultReport mFaults;
    std::optional<NotFiniteCensus> mCensus;
    std::optional<ZoneCounters> mZoneCounters;
    LogicalDevice::Reporting mReporting;   // last, so it ends first
};
```

The parts become members by value: they were `unique_ptr` so that `bringup/device.hpp` need not name later folders.
`~Device` waits idle and marks the clock first, as today. The getters stay `const` and hand out services, as DXVK's
`DxvkDevice` does; making the passes take narrower parts would change nearly a hundred constructors and enforce nothing
new.

### `apps/openmw`

```cpp
// engine.hpp   [upstream]
class Engine
{
public:
    Engine(Files::ConfigurationManager& configurationManager, EngineHost& host);   // `setHost` goes
private:
    EngineHost& mHost;                       // outlives the engine: both are its maker's, the host made first
};

// mwrender/rtx/playedhost.{hpp,cpp}
/// The played game as the engine's host: the ray tracer or the fatal error box, and the defaults for the rest.
class PlayedHost final : public OMW::EngineHost
{
public:
    explicit PlayedHost(std::filesystem::path logFolder);
    std::unique_ptr<Renderer> createRenderer(const RendererSpec& spec) override;   // through `startRenderer`
private:
    std::filesystem::path mLogFolder;
};
```

### The mirror

```cpp
// mirror/reading/materialreading.{hpp,cpp}: struct MaterialReading, and
MaterialReading readShading(std::span<const Shading> shading, ThreadContent& thread);
void chainOf(std::span<const Shading> shading, std::vector<const osg::StateSet*>& into);

// mirror/walk/sceneextractor.hpp
class SceneExtractor final : public SceneAdopter
{
public:
    /// The world's walk, open from the graph's descent to its close, so the ring is collected inside it.
    class WorldWalk
    {
    public:
        WorldWalk(SceneExtractor& extractor, const osg::Node& root, std::size_t anchor, const WalkTold& told);
        ~WorldWalk();                         // what `WalkGuard` does, however the walk ended
        ExtractionStats close();              // thaws, flushes the emitters and makes the glows; once, asserted
    };
    void openDetach();                        // the epoch passed, ahead of what the ring lets go of
    Retirement closeDetach();                 // thaws and retires
    // extract, extractPrecipitation, retire and the adopter's half as today; nothing here names CellStreamer
};
// mirror/cells/cellstreamer.hpp: `collect` and `releaseHolds` as today; `adoptsThrough` goes with its one caller.
```

### The game-side owner, `apps/openmw/mwrender/rtx/`

```cpp
// run/runsetup.hpp: SteppedExpiry, RunSetup, the describe functions, askedValidation, askedBackend, playedRunSetup.
// rtxrun.hpp (root): FrameContext, RtxRun, PlayedRun, RtxSetup. run/framereport.hpp keeps WalkReport and FrameReport.

// frame/framesettings.hpp
/// What a menu moved since the last frame, applied at the next one's start.
class FrameSettings
{
public:
    explicit FrameSettings(Rtx::Upscale upscale);
    /// Takes what changed, logs it, and gives the land's reach where that moved.
    std::optional<Rtx::LandReach> take(const Settings::CategorySettingVector& changed, Rtx::UpscalerChoice standing);
    void setVerticalSync(Rtx::VerticalSync mode);
    void apply(Rtx::Renderer& renderer, std::optional<Rtx::Upscale> stopUpscale);
};

// frame/sessiontimes.hpp
/// How the frames ran: this frame's arrival, the stretch since a cut, the session, and the title's rate.
class SessionTimes
{
public:
    FrameLedger::Arrival arrive(FrameLedger::Clock::time_point now, const AsideSpan& aside,
        FrameLedger::Clock::duration held, bool paused);
    void addInterfacePresent(FrameLedger::Clock::duration took);
    void leave(FrameLedger::Clock::time_point now, FrameLedger::Clock::duration present, const Rtx::FrameSpend& spend);
    bool addToTitle(double frameMs);
    const char* writeTitle(std::string_view note);
    void closeStretch();
    void logSession() const;
private:
    FrameLedger mLedger;
    FrameTimer mTimer;
    Rtx::FrameTimeHistogram mStretch;
    Rtx::FrameTimeHistogram mSession;
};

// frame/eyereader.hpp
/// The game's camera as the trace takes it, and the one line said of a camera it refuses.
class EyeReader
{
public:
    std::optional<Rtx::Viewpoint> read(
        const SceneFrame& frame, const osg::Matrixd& view, const Rtx::FrameExtents& extents);
private:
    bool mRefused = false;
};

// content/contentstanding.hpp
/// What turns files into content on the device, and what of it stands. Opens and closes residency's frame.
class ContentStanding
{
public:
    enum class Arrivals : std::uint8_t { AsTheyCome, Awaited };
    ContentStanding(const std::optional<std::filesystem::path>& store, std::size_t threads);
    void stand(Rtx::Renderer& renderer);                                   // once the backend says its arenas
    void open(Rtx::Renderer& renderer, Arrivals arrivals, std::chrono::duration<double> step);
    void close(Rtx::Renderer& renderer);
    ContentPipeline& getPipeline();
    Rtx::Residency& getResidency();
private:
    ContentPipeline mPipeline;
    std::optional<Rtx::Residency> mResidency;
};

// view/queuedview.hpp
/// A picture the queue draws or an overlay it finishes. `ViewQueue` names these two and no view.
class QueuedView
{
public:
    virtual bool isOfWorld() const = 0;
    virtual bool holdsRoom() const = 0;
    virtual bool waitsForGround(const Rtx::CellStreamer& ring) const = 0;
    virtual bool coversFromAbove(const osg::Vec2f& over) const = 0;
    virtual void draw(const Rtx::CellStreamer& ring, const osg::FrameStamp& posing, Rtx::Released& releasing) = 0;
    virtual void handOver(const osg::FrameStamp& posing, Rtx::Released& releasing) = 0;
    virtual void abandon() = 0;
protected:
    ~QueuedView() = default;
};
class FinishedOverlay { public: virtual void finish() = 0; protected: ~FinishedOverlay() = default; };
```

`ViewSchedule<View>` folds into `ViewQueue`: it is a template only so that a test can hand it a view of its own, which
the interface now lets it do. A view still tells the queue when it opens, asks and closes, since the game owns the view.

`RtxRenderer` keeps the seam, the phases, the composition and the order of a frame. `WalkContext` becomes its member,
ahead of the mirror, which takes it by reference as the sky, the poser and the views do.

### Smaller types

- **`Rtx::RendererReports`** (`renderer/rendererreports.hpp`): the thirteen `const` virtuals of `Rtx::Renderer`, as a
  base of their own, so that who only reads the backend is handed no way to steer it.
- **`FrameContext`** (`rtxrun.hpp`): `mBackend` becomes `const Rtx::RendererReports&`; beside it stand
  `Rtx::PictureRenderer& mPictures`, for `finishGuiTraces`, and `Rtx::FrameExtents mExtents`. The other members stay.
- **`alignUp(value, alignment)`** (`common/align.hpp`, unsigned integers, 64-bit): replaces `roundUp` in
  `slotledger.cpp:16` and `nulldevice.cpp:15` and `alignUp` in `memory.hpp:30`.

## Target: ownership

```
main (apps/openmw)
├─ owns PlayedHost : EngineHost
└─ owns Engine
   ├─ borrows EngineHost& (main's, for the engine's life)
   └─ owns unique_ptr<MWRender::Renderer> = RtxRenderer
      ├─ owns PlayedRun;  borrows RtxRun& (its own PlayedRun, or the harness's Session, which outlives it)
      ├─ owns RtxWindow
      ├─ owns unique_ptr<Rtx::Renderer> = VulkanRenderer
      │  ├─ owns Instance ─ owns ValidationLog
      │  ├─ owns Device
      │  │  ├─ owns LogicalDevice ─ borrows LossReporter (Device, from the end of its making to its teardown)
      │  │  ├─ owns Timeline            borrows LogicalDevice
      │  │  ├─ owns Graveyard           borrows LogicalDevice, Timeline
      │  │  ├─ owns MemoryAllocator     borrows LogicalDevice, Timeline
      │  │  ├─ owns MemoryBudget        borrows MemoryAllocator
      │  │  ├─ owns CommandPool         borrows Graveyard, MemoryAllocator, Timeline
      │  │  ├─ owns ContentArena        borrows Graveyard, MemoryAllocator
      │  │  │  └─ owns ChunkSupply ══ thread: blocks asked and given, under its monitor
      │  │  └─ owns PipelineCache, PipelineReport, FaultReport, NotFiniteCensus, ZoneCounters
      │  └─ owns the passes, FrameRing, SceneSlots, DisplayChain, GuiDrawer, PictureTracer, Presenter
      │     └─ borrow Device&;  TraceKernels ══ compile threads (Job, bounded by the kernels)
      ├─ owns ContentStanding
      │  ├─ owns ContentPipeline
      │  │  ├─ owns ContentStore::Store ══ writer thread
      │  │  ├─ owns BufferPool (bound sPoolBytes)
      │  │  └─ owns TextureHands ══ worker threads: FeedRequest in, FeedArrival out (bound sInFlightMost)
      │  └─ owns Residency             borrows nothing; device and feed at each call
      ├─ owns SceneIdentities
      ├─ owns WalkContext              the frame thread's alone
      ├─ owns WorldMirror              borrows WalkContext, SceneIdentities, Store*
      │  ├─ owns SceneDesc
      │  ├─ owns ContentSource, TracedGroundcover
      │  ├─ owns SceneExtractor        borrows SceneDesc, WalkContext
      │  ├─ owns CellStreamer          borrows SceneAdopter& (the extractor, declared before it)
      │  │  └─ owns CellSupply ══ reader thread: CellTable under one monitor (bound sReadAheadMost)
      │  └─ owns CompositeQueue
      ├─ owns SkyReader, DrawablePoser, DebugWalk
      ├─ owns ViewQueue                handle QueuedView* → the views below, each registered for its life
      ├─ owns FrameReader, FrameSettings, SessionTimes, EyeReader
      └─ borrows MyGUIRtx::RenderManager* (WindowManager's, which outlives every frame)

LocalMap, CharacterPreview, GlobalMap (the game)
└─ own TracedView, TracedOverlay       borrow ViewQueue&, PictureHost (the renderer outlives them)

main (apps/rtxtool)
└─ owns Session : EngineHost, RtxRun   owns Stager, Measurer, StopWriter, keys; borrows Engine for the run
```

**Shared ownership, every case:**

| where | verdict |
|---|---|
| `PendingPaints::mTile`, `TracedOverlay::paintTile` (`shared_ptr<OffscreenView>`) | **kept**: the local map drops a cell's view when it unloads, and a paint asked of it waits for the frame that drew it. Neither ends last by rule. The type is the seam's, shared by `LocalMap`. |
| `worldmirror.cpp:176` (`make_shared<vector<ref_ptr>>`) | **kept**: what upstream's `UnrefQueue::push` takes; the vector has one holder. |
| `Job::mDone`, `TraceKernels::mDrawn` (`shared_future<void>`) | **kept**: one owner each; `get` is called again after it answered, which `std::future` forbids. |
| `osg::ref_ptr` in scenes, templates, feeds | **kept**: the content loader's graph is reference counted, and a reader thread holds it while the game lets go. |
| `Atomic` and `mutex` members | **kept**: each guards one hand-over between named threads. |

## Target: calls

```
Engine::frame                                                                      [OpenMW]
└─ MWRender::Renderer::renderFrame → RtxRenderer::drawFrame(const SceneFrame&, const AsideSpan&)
   ├─ SessionTimes::arrive(now, aside, held, paused) -> FrameLedger::Arrival
   ├─ SkyReader::step(...)
   ├─ RtxWindow::fit
   ├─ FrameSettings::apply(Rtx::Renderer&, stopUpscale)                            [rebuilds targets: throws DeviceError]
   ├─ ContentStanding::open(Rtx::Renderer&, Arrivals, step)
   ├─ WorldMirror::mirror(frame, view) -> ExtractionStats
   │  ├─ SceneExtractor::extractPrecipitation, extract (the sea)
   │  ├─ CellStreamer::follow(const WorldAround&)
   │  ├─ SceneExtractor::WorldWalk walk(root, anchor, told)
   │  ├─ CellStreamer::collect(frame, eye)
   │  │  └─ SceneAdopter::adoptMesh, adoptMaterial                                 [into SceneDesc]
   │  ├─ walk.close() -> ExtractionStats
   │  └─ SceneExtractor::retire() -> Retirement
   ├─ RtxRenderer::traceWorld(frame, view, report)
   │  ├─ EyeReader::read(frame, view, extents) -> optional<Viewpoint>
   │  ├─ Rtx::Renderer::collectFrame() -> optional<FrameResult>                    [waits on the device]
   │  │  └─ CommandPool::waitFor(value, what)
   │  │     ├─ Timeline::waitFor                                                   [stall: LogicalDevice::describeStall, ends]
   │  │     ├─ Graveyard::collect
   │  │     ├─ MemoryAllocator::collect
   │  │     └─ CommandPool::collect
   │  ├─ ViewQueue::finishOverlays() → FinishedOverlay::finish()
   │  ├─ WorldMirror::hand(scenes, residency, feed, spend) → Residency → ResidencyDevice::handOver   [I/O: GPU]
   │  ├─ ViewQueue::draw(...) → QueuedView::draw → Rtx::PictureRenderer::traceGuiTexture
   │  └─ Rtx::Renderer::renderFrame(const FrameRequest&) -> FrameTraced            [I/O: GPU]
   ├─ ContentStanding::close(Rtx::Renderer&)
   ├─ RtxRun::frame(const FrameContext&, const FrameReport&)                       [the harness's hook]
   └─ RtxRenderer::leaveWorldFrame → Rtx::Renderer::presentFrame                   [I/O: GPU]
      └─ SessionTimes::leave(now, present, spend)

RtxRenderer::standWhole → coverFrame, looped to a bound of sStandWholePatience without progress
WorldMirror::detach
├─ CellStreamer::follow(WorldAround{})
├─ SceneExtractor::openDetach()
├─ CellStreamer::releaseHolds()
└─ SceneExtractor::closeDetach() -> Retirement
```

Three edges point up, each through an interface the lower layer declares. `CellStreamer` calls the extractor through
`SceneAdopter`; `LogicalDevice` calls `Device` through `LossReporter`, once, as the process ends; and `RtxRenderer` calls
the harness through `RtxRun`.

## Decisions

- **One library a folder, each naming its direct dependencies**, the table above being CMake's. Refused: the linear
  chain, which grants every layer all that precede it; a library per feature group, which leaves the folders inside it
  to the test alone. This is what GN and Bazel hold a build to: a target includes only from targets it names
  ([`gn check`](https://chromium.googlesource.com/chromium/src.git/+/47.0.2493.2/docs/gn_check.md),
  [layering check](https://maskray.me/blog/2022-09-25-layering-check-with-clang)).
- **CMake states the graph once.** `openmw_rtx_library(<target> FOLDER … DEPENDS … SOURCES … HEADERS …)` links the
  dependencies and appends a line to `rtxlibraries.txt` in the build tree; `RtxSourceTreeTest` reads that in place of
  `sFolderOrders`, `sFences` and `sBackendReachesUpTo`. A nested folder is a folder like any other.
- **Three checks, each seeing what the others cannot.** CMake refuses a cycle (`GLOBAL_DEPENDS_NO_CYCLES`; without it a
  cycle of static libraries configures, tried on a toy). The test refuses an include of a library not named, headers and
  GLSL included, on every system. The linker refuses a function declared low and defined high
  ([`--warn-backrefs`](https://lld.llvm.org/ELF/warn_backrefs.html) with `--fatal-warnings`, the three OpenSceneGraph
  archives the ten references lead to excluded by name), which is how root cause 1 stayed hidden. Its documentation says
  it does not catch every case, so it stands beside the test and not in its place.
- **Refused: Clang's `-fmodules-decluse`.** It works under the pinned Clang without `-fmodules` (tried on a toy) and
  would fail at the compile, but it checks a header only when its own library's source includes it and says nothing
  under MSVC, and it needs a module map of every header. The test already covers both.
- **The device is split at the `VkDevice`**, as wgpu-hal splits
  [`DeviceShared`](https://wgpu.rs/doc/wgpu_hal/vulkan/struct.DeviceShared.html) from its `Device` with the allocators.
  Refused: DXVK's way, a device that hands itself to its parts (`DxvkObjects(DxvkDevice*)`), which is today's. This
  replaces the decision "The device's folders have an order of their own" in `docs/architecture.md`.
- **A lost device is described through a hook the owner sets**, as Mesa's runtime asks a driver through
  [`check_status`](https://fuchsia.googlesource.com/third_party/mesa/+/main/src/vulkan/runtime/vk_device.h). Refused: an
  exception caught above, since the report is taken before anything unwinds.
- **The allocator retires its own ranges** against the same clock. Refused: one graveyard over a variant, which made the
  layer below memory name memory; a type-erased burial, which loses the range's size and use.
- **Every wait is the command pool's**, so none is made without the collect it owes. Refused: a callback from the
  buffer.
- **The world's walk is a scope the mirror's owner opens and closes.** The decision "The ring is collected inside the
  world's walk, the walk told its frame at the call" stands. Refused: an interface for the walk's guest, a second
  virtual type for one caller.
- **`contentstore` and `platform` stay in `openmw-components`.** Each has no cycle by symbol. As libraries below it they
  would need `Log` and `Files::pathToUnicodeString` moved below it too, a split of upstream's library for no edge cut.
- **`mirror/cells` keeps its order by thread** (`read`, `supply`, the frame's), as `docs/architecture.md` decided.
- **The played game is a host too** *(user)*: `main` hands the engine a `PlayedHost`, as the harness hands it a
  `Session`, so the engine names no renderer and always has a host. Refused: the engine making the ray tracer, which
  names the game, and so holds both in one library. Upstream merges pay about ten lines of `engine.cpp`, the
  constructor in `engine.hpp` and two lines of `main.cpp`.
- **The settings' ray tracing names stand below the settings** *(user)*, in `components/rtx/options`. Refused: leaving
  them where the frame is, a cycle no symbol crosses today and CMake could not be told to refuse. Upstream merges pay
  one line of `components/CMakeLists.txt` and the path in eleven includes the fork itself added.
- **A library a folder and not one a subsystem** *(user)*, about forty: inside a subsystem only the include test would
  hold the order. The archives are thin, so a link copies nothing more.
- **The device is split whole** *(user)*: any half of the split keeps the cycle.

# 2. Plan

Each batch leaves the build and the tests green. Whoever addresses an item deletes it. Items on upstream's files are
marked **[upstream]**: approved, and each recorded in `.notes/UPSTREAM.md` as it lands.

## Batch 1. Say what is true of the link, and check it

`cmake/Flags.cmake`, `components/rtx/CMakeLists.txt`, `docs/architecture.md`.

- [ ] `components/rtx/CMakeLists.txt:1`: the comment says a file reaching a later layer fails to link. It does not under
      lld. State which check holds what.
- [ ] `docs/architecture.md:41`: "the link lines keep it out" is false in the same direction. The include test does.
- [ ] `cmake/Flags.cmake:93`: add `-Wl,--warn-backrefs`, `--warn-backrefs-exclude` for `libosgAnimation.a`,
      `libosgSim.a` and `libosgUtil.a` (it matches the archive referred to, not the one referring, tried on a toy), and
      `-Wl,--fatal-warnings`, to the executables' flags. Show that it matches: a scratch function declared in `common`
      and defined in `scene` must fail the link.

## Batch 2. Cut the cycles that are one file wide

`rtx/scene`, `rtx/renderer`, `rtxvulkan/trace`, `rtxtool/model`, `rtx/tables`.

- [ ] `uvdensity.cpp:9`, `residency.cpp:18`: drop the includes; name what they were leaned on for, if anything.
- [ ] `traceinputs.hpp:52,62`: `TraceBind` and `TraceLayouts` to `tracelayouts.hpp`.
- [ ] `finding.{hpp,cpp}`: `findingName`, `findingNamed`, `FindingVerdict`, `verdictOf`, `listFindingKinds`,
      `FindingPlaced` and `placedOf` to `findingkind.{hpp,cpp}`; `expectations.cpp` includes that alone.
- [ ] `blockfile.cpp:322`: `readPlace(const BlockFile&, const BlockField&, Place&)` in `place.{hpp,cpp}`.
- [ ] `bluenoise.hpp`, `fognoise.hpp`: the extents to `common/tableshapes.hpp`.
- [ ] `slotledger.cpp:16`, `nulldevice.cpp:15`, `memory.hpp:30`: one `alignUp` in `common/align.hpp`, tested at nought,
      at a multiple, one below it and one above it.

## Batch 3. Move the core's files into the target's folders

Paths, includes, CMake lists and the test's orders only.

- [ ] `common/`: containers to `containers/` (`bufferpool classanswers emptying leasedpool namehash pointhash retiring
      rowspan rowvector runs scratch slotledger slots steadymap`), threads to `threads/` (`job ownedby parallel
      stepped`).
- [ ] `common/{menu,namedenum}.hpp`, `frame/{upscale,frameextents}.hpp` to `options/`. **[upstream]** for the
      includes in `components/settings`, `apps/launcher` and `apps/openmw/mwgui`.
- [ ] `renderer/`: `residency residencyblocks residencydevice residencyop residencyplan missingresidents` and
      `preprocess/texturefeed.hpp` to `residency/`; `slot.hpp` to `scene/`; `shaderset.hpp` to `common/`.
- [ ] `preprocess/`: `contentbytes contentcache contentcodec contentpass contentstats filekeys headerderived
      imagefactcache stampedrecords texelreads` to `preprocess/passkit/`.
- [ ] `mirror/`: `billboardfacing chainkeys extractionstats flipbook lightbuilder meshreader mirrorpass modelderivation
      modelfold nodekind released shading statereading surfacedescription walkcontext worlddescent` to
      `mirror/reading/`, the rest to `mirror/walk/`.
- [ ] The tests of each follow it, as the test tree mirrors the sources.

## Batch 4. Open the world's walk from the mirror

`rtx/mirror`, `mwrender/rtx/worldmirror.*`.

- [ ] `materialresolver.{hpp,cpp}`: `MaterialReading`, `readShading` (`MaterialResolver::read` today) and `chainOf` to
      `reading/materialreading.*`.
- [ ] `sceneextractor.cpp:658,695,760`: `WorldWalk`, `openDetach`, `closeDetach` in place of the `CellStreamer&`
      parameters. `WalkGuard` folds into `WorldWalk` and the two other extracts.
- [ ] `worldmirror.cpp:195,333`: call them as the call graph shows. The order inside the walk does not move.
- [ ] Tests: `extractor/frozen.cpp`, `cells/cellstreamer.cpp`, `cells/materialsahead.cpp` through one shared helper that
      opens, collects and closes; add a walk that throws between the two, whose scene is still marked and whose pass is
      closed. The death test of a stranger's ring goes with `adoptsThrough`.
- [ ] `./omw repeat --pairs=10`: the frame reads all of this.

## Batch 5. One library a folder, and one statement of the graph

`cmake/`, `components/rtx/CMakeLists.txt`, `components/rtxvulkan/CMakeLists.txt`, `sourcetree.cpp`,
`docs/architecture.md`.

- [ ] `openmw_rtx_library` in `cmake/RtxLibraries.cmake`; the core and the backend through it; `rtxlibraries.txt`
      written.
- [ ] `device/` is one library here: its folders are a cycle until batch 6.
- [ ] `GLOBAL_DEPENDS_NO_CYCLES` on. **[upstream]** `openmw-components` links `openmw-rtx-options` and
      `openmw-rtx-shaders`, which stop linking it. Upstream's own static libraries must pass it too, or it stays off.
- [ ] `openmw-rtx-vulkan-*` link `openmw-rtx-vulkan-api` publicly among themselves; the root links them privately, so a
      host still meets no Vulkan type.
- [ ] `sourcetree.cpp`: read the edges; an include outside a library's own folder must name one of its direct
      dependencies; a dependency no include uses is a finding too. Drop the orders, the fences that the edges now say,
      and the check of the document's order. Keep the fence of `instruments` from `apps/openmw`.
- [ ] `docs/architecture.md`: the two folder tables say what a folder holds, not its order; the CMake file states the
      edges.

## Batch 6. Split the device

`components/rtxvulkan/device/` and the sites that make an `Owned`. The device tests run on a card.

- [ ] Moves first, on their own: `handled.hpp` out of `owned.hpp`; `timeline`, `graveyard`, `owned`, `readstamp`,
      `handles` to `lifetime/`; `device.hpp` beside `device.cpp`.
- [ ] `LogicalDevice`, `LossReporter`; `checkVk` and its kin take the first.
- [ ] `Graveyard` over handles; `MemoryAllocator` retires its ranges; `buryMemory`, `buryHandle`, `vulkanHandleOf` go.
- [ ] `CommandPool` takes the waits; `Buffer::waitIdle` and `ReadStamp::waitIdle` become `awaitRead` at their ten
      callers.
- [ ] `Device` owns its parts by value, in the order declared above.
- [ ] The five folders of `device/` and its root become libraries, which the link then checks.
- [ ] Tests: a handle and a range buried under one submit go back at the same wait and not before; a loss met while the
      device is being made is described without a reporter; two `Reporting` at once is a death.
- [ ] `docs/architecture.md:594`: replace "The device's folders have an order of their own" with the split's decision.
- [ ] `./omw repeat --pairs=10`, and `./omw release bench` against the commit before: a second lock is taken where
      memory is buried.

## Batch 7. Give the game-side renderer one job

`apps/openmw/mwrender/rtx/`.

- [ ] Folders first, on their own: `run/`, `world/`, `content/`, `view/`, `frame/`. `classmasks` and `scenecontent`
      stand in `world/`, which `content/` reads.
- [ ] `rtxrun.hpp`: `RunSetup` and what describes it to `run/runsetup.*`; `FrameContext` from `framereport.hpp` to
      `rtxrun.hpp`.
- [ ] `WalkContext` from `WorldMirror` to `RtxRenderer`; `getWalkContext` goes.
- [ ] `FrameSettings`, `SessionTimes`, `EyeReader`, `ContentStanding` out of `RtxRenderer`, tested without a device. The
      null backend serves the first and the last.
- [ ] `ViewQueue` over `QueuedView` and `FinishedOverlay`; `ViewSchedule` folds in, its tests onto the interface.
- [ ] `RendererReports`; `FrameContext` hands the harness that in place of the whole backend.

## Batch 8. The game's side as a library

`apps/openmw`, `apps/rtxtool`.

- [ ] **[upstream]** `PlayedHost` in `mwrender/rtx/`; `Engine` takes its host at construction, at `main.cpp:201` and
      `hosted.cpp:147`; `engine.cpp:207,238,482,617,710,718` ask it without testing for one;
      `createrenderer.cpp`, `createRenderer` go; `GlRenderer` stays built and unstarted.
- [ ] `openmw-rtx-run` (static) and `openmw-rtx-game` (objects, over `openmw-lib`'s compile requirements alone, since
      the game's library is one of objects and each program links both).
- [ ] `apps/rtxtool`: `pictures/`, `line/`, `window/`, `hosted/`; `linerefused.hpp` to `model/`. The library links
      `openmw-rtx-run`, and its includes of `mwrender/rtx` end at `run/`.
