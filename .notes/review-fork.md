# Review of the fork's code

The fork's own code at `0ad299ce43`, read in nine parts. Nothing was edited. **Confirmed** means the fault was followed through the code from
end to end; where a probe or a script showed it, the item says so. **Plausible** names the link nobody checked.

Not reviewed: the tests in `apps/components_tests/rtxvulkan/trace/visibility/` beyond `specular.cpp` and parts of `shadow.cpp`, `light.cpp`,
`filter.cpp` and `pane.cpp`; `rtxvulkan/trace/wavefield.cpp`; most of `components/graphite`; `apps/openmw/mwrender/objectstorage.hpp`.

The debug suites pass, 13 of 13 in 11.3 s. No GPU or component test takes over a second, so test speed asks for nothing.

# Proposal

## Root causes

1. **A question of one scope is answered from another.** The wait for the world counts what the inventory doll's scene lacks, which that wait
   never hands over, and a map tile waits for the doll's textures too. A covered frame leaves a view to a flush that does not come. A tour's
   plan says a leg goes on from the leg before, and nobody asks whether that leg was flown.
2. **One draw's odds stand for two quantities.** A glossy surface draws its lamp by diffuse light plus highlight, and the ray's answer is then
   read as the share of the diffuse light alone.
3. **Code from the edited tree runs in a job that was handed a secret.** The cage holds the agent and not the steps after it, which format
   and merge with the tree's own driver.
4. **Shared places on a host have no owner.** `out/deps`, a remote host's GPU clock, its scheduled task and the libraries' staging folder are
   each changed by several runs at once.
5. **Absence and failure are written as ordinary values.** A stamp of nought, a hit share of nought, an SSH status of 255, a file name that
   matches nothing, an empty `perf` report: each reads as a normal answer.
6. **One fact is written by hand in several places.** The bench header's two lists, the acceleration structure's size query, a chain's bytes,
   the help's list of findings, the opening of residency, and about forty doc comments that name what has since moved.
7. **Some files hold several owners' work.** `device/`, `cells/held.hpp`, `benchrecord` and `remote.py`; the first is the backend's one real
   folder cycle.

The seam between the renderers, the core's independence of Vulkan, thread hand-overs and the light transport apart from cause 2 held up.

## Data structures

### The world's lack (cause 1)

```cpp
// components/rtx/renderer/missingresidents.hpp, public
/// What one scene lacked at its own hand-over.
struct SceneLack
{
    MissingResidents mShown;               // HoldTier::Shown and above
    MissingResidents mNear;                // HoldTier::Near and above
    std::uint32_t mDeferredTextures = 0;
};
// residency.hpp:     Residency::HandedOver gains `SceneLack mLack;`
// sceneuploader.hpp: SceneUpload gains `SceneLack mLack;`
// residency.hpp:     ResidencyReport loses mMissingShown, mMissingNear and mDeferredTextures
// residency.hpp:     bool isSettled(SceneSlot slot, HoldTier atLeast) const;      in place of the one over every scene
// apps/rtxtool/model/residencymost.hpp: void take(const Rtx::ResidencyReport& report, const Rtx::SceneLack& lack);

// apps/openmw/mwrender/rtx/viewschedule.hpp, ViewSchedule, public
/// What the frame does after the hand-over of the views that hold room.
enum class Follows : std::uint8_t { Flush, Nothing };
template <class Alive, class... Handed>
void handOverHolding(const Alive& alive, Follows follows, Handed&... handed);

// apps/openmw/mwrender/rtx/rtxrenderer.hpp, private
enum class Arrivals : std::uint8_t { AsTheyCome, Awaited };
void openResidency(Arrivals arrivals, std::chrono::duration<double> step);
```

- `SceneLack`: a lack is always of the scene its `SceneUpload` is of. The type enforces it: no report holds a lack without its hand-over. A frame
  that hands nothing over has an empty lack and still waits on its cells (`mCellsToStand`). `WorldLack` stays and is made from it.
- `Follows::Nothing`: a queued view is handed over and stays queued for its picture. `ViewQueue`'s signatures stay: its `handOverHolding`, which
  the covered frame alone calls, passes `Nothing`, and its `draw` passes `Flush`. A queued picture of the world holds no room of its own, so
  neither hands one over early.
- `openResidency`: `flush`, `awaitBlocks`, `openFrame`, in this order and nowhere else. `Awaited` empties both queues first.

### The lamps' share (cause 2)

```glsl
// components/rtxvulkan/shaders/lib/solid.glsl
struct HeldLamps
{
    float mWeight;          // W'k = Lk * Wk / Dk: the stratum's light, scaled by its draw weight over its diffuse light
    float mDiffuseOdds;     // o = d / w of the held lamp, in [0, 1]; one where the surface has no lobe
    vec3 mLobe;             // the rest as today
    float mStretchedRadius;
    bool mDrawn;
    uint mRow;
};
// components/rtxvulkan/shaders/lib/shadowed.glsl; the sky keeps `Shadowed`
struct ShadowedLamps
{
    vec3 mLight;            // sum(Lk), unshadowed
    float mShare;           // f = 1 - sum((W'k / W') * (1 - Vk) * ok), in [0, 1]
    float mInverseScale;    // 1 / S, S = W' / sum(Lk) >= 1; one where no lamp lights the surface
    float mPenumbra;
};
ShadowedLamps noShadowedLamps();                                    // no light, a share and a scale of one
ShadowedLamps dimmed(ShadowedLamps part, vec3 transmittance);       // the light alone
/// The lamps' light that got through, off the filtered share and the pixel's own scale.
vec3 lampedLight(vec3 light, float share, float inverseScale);   // light * clamp(1 - (1 - share) / inverseScale, 0, 1)
```

- `Lk` is the stratum's light after relief and darkening, `Dk` its diffuse light before both, with the albedo the draw's weight uses, `Wk` the
  sum of the weights and `Vk` what the ray let through. `Dk` of nought (a metal) gives the stratum no weight.
- With no lobe `o` and `S` are one, and the share is today's to the bit.
- `components/rtx/shaders/storageformat.h` gains `Rg16` (`STORAGE_RG16`), `GBUFFER_LAMPED_SHARE` becomes it, and the mask and tile passes go on
  reading `.r`. `mInverseScale` is stored as at least one step, so nothing divides by nought. Sixteen bits hold it to 1.5 % at a scale of 1000,
  where the lamps' diffuse light is a thousandth of what the ray was drawn for.
- The shadow filter's "open" bit is `mShare > 0`, as today.

### Harness (causes 1, 5, 6)

```cpp
// apps/rtxtool/model/runphase.hpp: AwaitingStop gains `bool mAfterMeasured = false;`
// RunSequence, public: whether the stop before the next was measured, neither failed nor passed over
bool followsMeasured() const;

// apps/rtxtool/session.hpp, private: `Already` only where the plan joins the stop to the one before and that one was measured
WorldStands standsAt(const Stop& stop) const;

// apps/rtxtool/verbs.hpp, replacing VerbPolicy::mMeasures
enum class FrameUse : std::uint8_t { Looked, Filmed, Timed };

// apps/rtxtool/model/premises.hpp, public
enum class PremiseScope : std::uint8_t { Run, Switchable };     // the two sides of an A/B may not differ in a Run premise
struct Premise
{
    std::string_view mKey;
    std::string mValueJson;
    std::string mShown;
    PremiseScope mScope;
};
struct RunIdentity
{
    std::string mBuild;                 // the version's description
    std::string mDevice;                // the card and its driver
    std::string mShaders;
    std::uint64_t mShadersDigest = 0;
    bool mCensus = false;
    std::vector<std::string> mContent;
};
/// Every premise once, in the report's order: the report and the record are both written from it.
std::vector<Premise> premisesOf(const BenchHeader& header);

// apps/rtxtool/toolline.hpp
class LineRefused : public std::runtime_error { using std::runtime_error::runtime_error; };
```

- `WorldStands`, which the measuring window has already, says it for the whole stop: `Staging`, `Measurer::begin(stop, stands)` and
  `TourWatch::begin(stop, stands)` take it, and only `standsAt` reads `Schedule::mContinues`. A tour's stops all name the cut's warm-up, which the
  window drops where the world stands already.
- `premisesOf` binds each settings struct whole by structured binding, so a new field does not compile until it has a place.
- `BenchHeader` gains `RunIdentity mIdentity` and `FrameUse mUse`; `mHashed` becomes `mKeepsFrames`, true where a stop has `mHash` or `mFilm`.
  What asked `mMeasures` for the radiance's width asks `mUse != FrameUse::Looked`.
- `std::optional<double> BenchPlace::mHitPercentLeast` replaces `mHitPercent`: the least over the measured frames, nothing where none answered.
- The record goes to version 3 and names its `Run` premises under `shared`.

### Remote runs and the driver (causes 4, 5, 7)

```python
# tools/omw/remotehost.py
@dataclass(frozen=True)
class RemoteLine:      # today's of remote.py, with its first two fields new
    verb: str
    env: list[tuple[str, str]]
    args: list[str]
    outputs: list[Path]
    inputs: list[Path]

class RemoteHost(Protocol):
    def prepare(self, build: Build) -> None: ...            # under the host's lock, which it lets go
    def run(self, line: RemoteLine) -> RunEnd: ...          # the run's own script takes the lock

# tools/omw/remoteended.py
@dataclass(frozen=True)
class Lost:            # the connection and not the run: nothing is fetched, nothing is cleared
    folder: str
RunEnd = RemoteEnded | Lost

# tools/omw/remotelinux.py: class LinuxHost
# tools/omw/remotewindows.py: class WindowsHost, today's with `prepare` and `run`; batch_quote, line_quote
# tools/omw/system.py
def tree_paths(names: list[str]) -> list[str]: ...      # refuses a name that is absent or outside the tree
# tools/omw/deps.py
def gersemi_dirs() -> list[Path]: ...                   # one a Python the pins list
def mypy_dirs() -> list[Path]: ...
def vcpkg_set(building: Path | None = None) -> Path: ...    # `building`: the build folder whose lock the caller holds
```

- A run has ended only where its folder holds `done`, which its script writes last with the harness's status. `remoterun.clear` takes a
  `RemoteEnded` alone. `Lost` exits `FAILED`.
- One harness a host, held by a file the kernel lets go when its last holder ends: `flock -n <runs>/lock` on Linux, taken before the clock is
  read; on Windows a `9> lock` over the script's whole body, which a second script cannot open and the harness inherits. `prepare` takes the same
  lock while it copies or checks out, so no build changes under a run, and lets it go before the script starts. Whoever slips in between holds the
  host, and this run is refused.
- `out/deps` is locked after a build folder's own lock and never before it. A switch of the set tries every other build folder's lock without
  waiting and is refused where one is held, so no two wait on each other.

### Content (causes 5, 6)

```cpp
// components/rtx/prepare/filestamps.hpp: `path`'s stamp, or nothing where it has none. Safe from any thread.
virtual std::optional<FileStamp> stampOf(VFS::Path::NormalizedView path) = 0;

// components/rtx/preprocess/texturehands.cpp, unnamed namespace
class TexelsTurn                         // lets go of a file's texels as a hand's turn on it ends, whatever it came to
{
public:
    explicit TexelsTurn(const osg::Image& file);
    TexelsTurn(const TexelsTurn&) = delete;
    TexelsTurn& operator=(const TexelsTurn&) = delete;
    ~TexelsTurn();
private:
    const osg::Image& mFile;
};
struct FilePlan
{
    TextureFormat mFormat;
    std::uint32_t mLevels;
    std::size_t mLaidBytes;              // nought where it is uploaded as the file holds it
};
Result<FilePlan, FeedFailed> planFile(const osg::Image& file, TextureEncoding encoding);

// components/rtx/image/textureformat.hpp, TexelLayout, public
std::size_t chainBytes(std::uint32_t width, std::uint32_t height, std::uint32_t count) const;
// components/rtx/preprocess/texture/chainpass.hpp, ChainPass, public
static ChainForm formOfHeader(const Input& input);

// components/rtx/prepare/contentpreparation.hpp, ContentPreparation, private
void nameStood();                        // after the hands are joined, takes no lock, before dropUnnamed
void fileWalked(Hand& hand);             // a job that stood never reaches it
```

- No `FeedDeferred` follows a file read: `make` compares `mLaidBytes` with the credit first.

### Backend (causes 5, 6, 7)

```cpp
// components/rtxvulkan/device/requirements.hpp
// OptionalExtensions gains `std::optional<DeviceOption> mYieldsTo;`, the spelling taken instead where both could be
template <class Given>
void settleOptions(std::span<const OptionalExtensions> options, std::span<bool> taken, Given&& given);

// components/rtxvulkan/scene/structurebuild.hpp
struct StructureSizes
{
    VkDeviceSize mStructure = 0;
    VkDeviceSize mBuildScratch = 0;
    VkDeviceSize mUpdateScratch = 0;
};
VkAccelerationStructureBuildGeometryInfoKHR describeBottomLevelBuild(
    const VkAccelerationStructureGeometryKHR& geometry, StructureMotion motion);
StructureSizes sizesOf(
    const Device& device, const VkAccelerationStructureBuildGeometryInfoKHR& build, std::uint32_t primitives);

// components/rtxvulkan/framering.hpp, FrameRing, private
bool isPictureOwed(std::uint64_t frame) const;

// components/rtxvulkan/upscale/upscalerhost.hpp
class UpscalerHost                       // what the run's upscaler needs of the instance and the device before either is made
{
public:
    UpscalerHost(UpscalerChoice choice, const HostFolders& folders);
    UpscalerChoice getChoice() const;
    std::vector<std::string> instanceExtensions() const;
    std::vector<std::string> deviceExtensions(
        VkInstance instance, VkPhysicalDevice device, const DriverProfile& driver) const;
    DlssAvailability dlssOn(const DriverProfile& driver) const;
    const Dlss::Application* getDlss() const;            // nothing where the run does not use it
private:
    UpscalerChoice mChoice;
    DlssLibrary::Folders mFolders;
    std::optional<Dlss::Application> mDlss;
};
// components/rtxvulkan/upscale/upscaler.hpp: Upscaler(const Device& device, const UpscalerHost& host);

// components/rtxvulkan/device/memory/memory.hpp, defined in device/queue/graveyard.cpp as buryHandle is
void buryMemory(const Device& device, DeviceMemory&& memory);
// components/rtxvulkan/device/queue/imageread.hpp
void readImage(const Device& device, const Image& image, VkImageLayout layout, GrowableBuffer& landing,
    std::span<std::byte> pixels, std::uint32_t level = 0);
void readImageFloats(const Device& device, const Image& image, VkImageLayout layout, std::vector<float>& values);
Image makeStandIn(const Device& device, VkFormat format, VkImageUsageFlags usage, std::string_view name);
```

- `settleOptions` drops unmet needs first and only then the spelling that yields, and runs before the features are first chained: no two options
  taken share a feature structure, since chaining one twice is a cycle in `pNext`. A spelling whose feature the query then refuses falls, and the
  one that yielded to it stays dropped, as both name one feature.
- `FrameRing::readPicture` asserts `!isPictureOwed(mFrame)`: a picture is written only when no queued report spans it.
- `UpscalerHost` is declared before the instance and outlives the device, as NGX keeps its pointers.

### Platform and mirror

```cpp
// components/platform/linuxtext.hpp
struct ProcessStat
{
    char mState = 0;
    std::uint32_t mParent = 0;
    std::uint32_t mThreads = 0;
    std::uint64_t mStartTicks = 0;
};
// Crash::ProcessStat keeps its Outcome and reads the text through LinuxText::processStat
/// The process that traces this one, off its `status`: nought where none does, nothing where the text does not say.
std::optional<std::uint32_t> tracerPid(std::string_view status);

// components/rtx/mirror/cells/, members unchanged
// stood.hpp: Stood        heldgrass.hpp: GrassPlacement, HeldGrass
// heldcell.hpp: ReferenceState, HeldReference, Placement, TurnedPlacement, HeldLight, RingAsk, HeldGround, HeldCell
// cellholds.hpp: CellHolds, AdoptedPart, HeldModel
```

## Ownership

```
Game (main thread)
└─ owns RtxRenderer
   ├─ owns Residency                    borrowed by each hand-over, between openFrame and closeFrame
   │  └─ returns SceneLack by value     → SceneUpload → FrameReport
   ├─ owns WorldMirror
   │  └─ owns SceneExtractor → owns CellStreamer
   │     ├─ owns CellHolds → owns HeldCell, HeldGrass
   │     └─ owns CellSupply             [thread: reader; crosses: PreparedCell, lent and given back]
   ├─ owns ViewQueue                    borrows View*, each of which leaves the list in its destructor
   ├─ owns ContentMemory → TextureHands [threads: hands; crosses: a job, held by one hand while InHand]
   │  └─ TexelsTurn                     borrows the file's image for one turn
   └─ owns VulkanRenderer
      ├─ owns UpscalerHost              declared before the instance
      ├─ owns Instance
      ├─ owns Device                    bringup, memory, queue, diagnostics
      │  └─ owns Graveyard              [bury from any thread; freed on the frame's]
      └─ owns FrameRing                 owns sFrameSlots + 1 pictures; a report borrows one until collected

Harness
└─ owns Session
   ├─ owns RunSequence                  answers followsMeasured()
   ├─ owns RunRecord → owns BenchHeader → owns RunIdentity
   └─ owns Measurer                     borrows the request and the record

omw remote
├─ owns RemoteHost (LinuxHost | WindowsHost)
│  └─ holds the host's lock             in prepare, then in the run's script there
└─ owns RunEnd                          clear() takes RemoteEnded alone

omw build, format, bootstrap
└─ holds out/deps/omw-deps.lock         while filling, switching or pruning
```

### Shared ownership today, each with its verdict

**Replaced**

| What | By |
|---|---|
| The mutex and condition in `ResourceSystem::arbitrate` | `Platform::sleepUnlessStopped` |
| `mManifestMutex` taken exclusively for a model that stood | a slot a job, folded in after the join; the mutex stays for walked jobs |
| `out/deps`, no lock | `omw-deps.lock` |
| A remote host's clock, build, task, staging folder and bundle | the host's lock, a task and a folder named for the run |

**Kept: the fork's or its library's `shared_ptr`**

- `std::shared_ptr<OffscreenView>` of a map tile: the map or the pending paint may let go first, and a test holds the case.
- The batch handed to upstream's `UnrefQueue`: that queue takes work items it copies.
- A rig's `InfluenceData`: upstream's type, only read here.
- `osg::ref_ptr` to images, headers, nodes, frozen roots and the textures of the interface: OpenSceneGraph's own counting of objects the game
  holds too. An identity map's key must hold the object, or its address is no identity.

**Kept: locks, atomics and futures across threads that no one thread can own**

- Core: `Job`, `LeasedPool`, `BufferPool`, `runInParallel`, `KeptStamps`, `ContentPreparation::mMutex`, `ImageDerivation`, `ChainAdmission`,
  `SourceIndex`, `RecordWrites`, the encoder's `once_flag`, `TextureHands`, `ModelDerivation`, `PredictedBands`, `CellSupply`, and
  `MaterialsAhead`'s two mutexes, always taken in one order. `OwnedBy` is a check and shares nothing.
- Store and caches: `ContentStore::Store`, `BudgetedObjectCache`, `CacheBudget`, `MemoryArbiter`, `Misc::Monitor`, the write counter of
  `wholefile.cpp`.
- Backend: `Graveyard::mLock`, `LargestOwed`, `ChunkSupply`, `ValidationLog`, `PipelineTally`, `PipelineCodeFolder`, `Timeline::mSubmitted`,
  `MemoryAllocator`'s three counts, `TraceKernels`' future and flags, volk's `once_flag`.
- Crash catcher: `mHangMutex`, `MonitorLog`, `MonitorRequests`, `MonitorState`, `SessionReports`, and the page's atomics, which shared memory,
  a signal handler or a C hook forces.
- OpenGL renderer: `FrameCapture::mMutex` and the framebuffer copy's frame, across OpenSceneGraph's draw thread.
- Harness: `LogTally`, `FileWriter`, `CardWatch`, `HomeKey`.

**Kept: one thread, several mutators in a fixed order**: `Residency`, `TextureArrival`, `TracePasses`, `TraceMedia`, `DisplayChain`. In the
shaders, the `direct` image, the stage record, the tile lists and the counters are ordered by the frame's barriers or are sums.

## Calls

```
RtxRenderer::standWhole                                   (a change of cells)
└─ coverFrame(frame, view, report)
   ├─ openResidency(Arrivals, step)
   ├─ WorldMirror::mirror(frame, view)
   ├─ handOver(frame, report)                             only where something is placed
   │  └─ handScene → Residency::handOver(HandOver) -> HandedOver{ mLack }
   ├─ ViewQueue::handOverHolding(posing, releasing)
   │  └─ ViewSchedule::handOverHolding(alive, Follows::Nothing, handed...)
   └─ Residency::closeFrame(device)
└─ StandWait::covered({ mCellsToShow, upload.mLack })     no other scene's residents

RtxRenderer::drawFrame
├─ openResidency(Arrivals, step)
├─ handOver(frame, report)
└─ ViewQueue::draw
   ├─ ViewSchedule::handOverHolding(alive, Follows::Flush, handed...)
   └─ ViewSchedule::draw                                  → OffscreenTrace::awaitsImages -> isSettled(its scene, Shown)

direct.comp                                               (a surface the eye found)
├─ weighLamps(...) -> Reservoir, a stratum
├─ heldLampsOf(...) -> HeldLamps                          works out mDiffuseOdds and mWeight
├─ heldLampRay -> [trace] -> Passage                      a stratum, as today
└─ shadowedLamps(...) -> ShadowedLamps → dimmed           → mShare, mInverseScale into GBUFFER_LAMPED_SHARE
shadowtiles, shadowmask → shadow filter                   read .r
composite.comp | atrouslevel.glsl
└─ lampedLight(light, filtered share, the pixel's own .g)

Session::beginStop
├─ standsAt(stop) -> WorldStands
│  └─ RunSequence::followsMeasured()
├─ Staging::stage(stop)                                   where Awaited
├─ Measurer::begin(stop, stands)
└─ TourWatch::begin(stop, stands)                         Already keeps the last frame's state
RunRecord::save, and the report it opens
└─ premisesOf(header) -> report text, record version 3    [I/O: file]
   └─ benchab.py refuses two sides whose `shared` differ

TextureHands::make(request) -> made | FeedDeferred | FeedFailed
├─ TexelsTurn(file)
├─ planFile(file, encoding) -> Result<FilePlan, FeedFailed>
├─ credit against mLaidBytes                              may answer FeedDeferred
└─ readTexels(file)                                       [I/O: file]

omw remote HOST VERB...
├─ LinuxHost | WindowsHost .prepare(build)                [I/O: rsync, git], under the host's lock
├─ .run(RemoteLine) -> RemoteEnded | Lost                 takes the host's lock
├─ RemoteEnded → fetch the outputs → remoterun.clear
└─ Lost        → names the folder, exits 1

upstream.yml
├─ merge → review                     each holds the credential, and after its agent runs git alone: edited.txt, commit, bundle
│  └─ laid-out → publish              no secret, contents: read; the review's bundle where there is one, else the merge's
└─ fix                                as merge and review
   └─ fix-laid-out → push             no secret, contents: read
laid-out, fix-laid-out: one composite action
└─ omw format of the files listed, those with conflict markers left → commit → merge of master → bundle

Device::Device
├─ settleOptions(options, taken, given)                   then the feature chain, each structure once
└─ checkVk(...)                                           the device words its own fault
```

## Module layout

```
components/rtxvulkan/device/
├─ bringup/      instance loaderlayers validation physicaldevice requirements extensionfilter driverprofile result handles owned
│                device.hpp bindingtable formats timeline readstamp
├─ memory/       memory memorybudget contentarena image buffer and the rest of today's folder
├─ queue/        graveyard commands batch uploads stagingring slottable growablebuffer blockrun blocktable blockedbuffer
│                joinedblocks frameslots imageread
├─ diagnostics/  gputimer zonecounters faultreport buffermarkers markerring notfinitecensus pipelinecode pipelinetally
│                pipelinereport pipelinecache
└─ device.cpp    makes and owns the parts of all four
Order: bringup → memory → queue → diagnostics → device.cpp, held by RtxSourceTreeTest.

components/rtx/mirror/cells/   stood → heldcell → heldgrass → cellholds → cellplacer, cellstreamer; contentmemory.hpp moves in
apps/rtxtool/model/            placefigures.hpp, premises.hpp, placereport.cpp (text), recordline.cpp (JSON)
tools/omw/                     remotehost ← remotelinux, remotewindows ← remote
```

Elsewhere the folders run in the order `docs/architecture.md` lists. The edge that stays is the mirror's root to `cells/` through
`sceneextractor.cpp`, since the ring is collected inside the walk. No other cycle needs breaking.

## Decisions

- **A lack belongs to a hand-over.** Refused: filtering the report's counts by scene at the reader, which leaves every reader to remember it.
- **A picture's wait is its own scene's.** `isSettled` takes the scene as `owes` and `holdsRoom` do. Refused: keeping the question over every
  scene, which no caller means.
- **A stop joins only a stop that was measured, said by the type the window has.** Refused: a second enum beside `WorldStands` with the same two
  answers; and handing `RunSequence` the schedule, as it knows no stop.
- **The lamps' share stores what was blocked, with a scale a pixel.** Its mean is exact: every draw of random two-stratum cases was enumerated,
  twice and separately, with an error of 4e-16, where today's estimate is off by about 0.1 on average over the same kind of cases. The
  ratio estimator the design follows keeps one shadow term over the light it is weighted by ([Heitz, Hill and McGuire
  2018](https://research.nvidia.com/publication/2018-05_Combining-Analytic-Direct)); here its weights and its light had come apart. Refused:
  - weighing the ray's answer and clamping it to one, which is as biased as today;
  - drawing by the diffuse light alone, which makes a highlight a firefly;
  - a second lamp and ray on glossy pixels, exact and dearer: **the fallback, if `noise` shows the filtered scale at highlights' edges or `direct`
    grows its registers.**
- **A job that ran an agent runs nothing of the tree.** GitHub's guidance is that a privileged workflow [must not check out untrusted
  code](https://docs.github.com/en/actions/reference/security/secure-use), and the 2025 `changed-files` attack [read secrets out of the runner's
  own process](https://www.sysdig.com/blog/detecting-and-mitigating-the-tj-actions-changed-files-supply-chain-attack-cve-2025-30066), so an earlier
  step's secret is in reach of a later one. That this workflow's token can be read so was not tried. GitHub's own
  [pattern](https://securitylab.github.com/resources/github-actions-preventing-pwn-requests/) is the same split: a job without privileges handles the
  untrusted tree and hands its result on. Two such jobs do, as the review's bundle replaces the merge's. Refused:
  - denying the agent the driver's files, since a formatter's configuration and upstream's own files can carry code too;
  - running master's copy of the driver in the same job: its root is its own folder, and the formatter's configuration and definitions come from
    the tree it formats;
  - holding a changed driver for a person: the merge itself edits `tools/omw/integration.py` whenever upstream moves its example suite, and the
    agent can change any file CI runs all the same.
- **The end of a remote run is a file it writes last.** `ssh` answers [255 for its own failures](https://man.openbsd.org/ssh), so its status
  cannot tell a dropped link from an ended run. Refused: treating 255 alone as lost, which loses a run that did end.
- **One harness a host is the kernel's to hold.** A lock on an open file [goes with its last
  holder](https://man7.org/linux/man-pages/man1/flock.1.html), so a run that dies leaves none behind. Refused: asking `schtasks` for a running task,
  whose status is a word in the host's language; a lock around the run alone, under which another run's copy still changes the build.
- **A run on Windows is ended by its process tree.** `schtasks /end` [stops only the program the task
  started](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/schtasks-end) and names `taskkill` for the rest, whose
  [`/t`](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/taskkill) takes the children too. The shell to end is the
  one whose command line names the run's folder.
- **The record carries its premises, and the reader refuses a difference.** Google Benchmark writes a run's
  [context](https://github.com/google/benchmark/blob/main/docs/user_guide.md) beside its results; the refusal is ours. Refused: adding the missing
  fields to the two lists by hand, which is how they came apart.
- **Each spelling of the present fences needs its own instance half.** The registry ties
  [`VK_EXT_swapchain_maintenance1`](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_swapchain_maintenance1.html) to the EXT surface
  extension and [`VK_KHR_swapchain_maintenance1`](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_swapchain_maintenance1.html) to the
  KHR one, so the instance enables both where it can and the device settles on one.
- **`device.hpp` and `device.cpp` part** (the user's choice). Lower folders name the device; only the root makes its parts. A breach of "a source
  beside its header", said where the order is tested. Of today's includes six then go against the order, and batch 11 ends each. Refused: leaving
  the folder as it is, its cycle with it; moving both to the root, which leaves 22 lower files including upward; handing every class the narrow
  parts it uses, a far larger change for the same order. This corrects `.notes/todo.md`, whose lists leave 27 includes against the order, and
  whose forward declaration in `Graveyard` cannot work, as `Burial` holds a `DeviceMemory` by value.
- **A picture's bound is asserted, not widened.** Refused: five read-back pictures for a caller that does not exist, each a whole output frame of
  host memory.
- **`` `Type::member` `` in a doc comment is checked by `omw lint`.** A script over the whole fork checked 2,821 such names in 2 s, following bases
  and aliases, and 45 name nothing: two of them mean a template's parameter and one a library's type without its namespace, and are
  reworded; the rest are out of date. Refused: a test, whose own limit is a second; and correcting them once, since moves will leave more.
- **Two of the fork's own lines in upstream's files change** (the user's yes): `ResourceSystem::arbitrate`'s wait and `Platform::init`'s comment.
  Refused: leaving the wait written twice, and a comment that says less than `init` does.
- **Fences and code spans are read by CommonMark's rules** ([0.31.2](https://spec.commonmark.org/0.31.2/)). Refused: neutralising text inside code
  as well, which shows the marks to a reader.

## Found and not planned

- `BufferPool` may keep up to 256 MiB free after a burst of loading. No measurement shows that it matters, and letting go costs allocations while
  cells load.
- Extent equality is written seven ways: one line each, no fault.
- Merging `applyViewMask` with `applyWorldShown`, splitting `RtxRenderer`, and the two-way folder pairs `platform` with `misc` and with `files`,
  `crashcatcher` with `debug`, and `mwrender` with its `rtx`: no defect comes of them.
- Two pieces of the backend serve the tests alone: `TextureArrival::getRecordedBarriers` and `GuiTextures::read`. Each is a few lines and the only
  way to see what it shows.
- `toneMapGrey` states the tone curve again for a grey. The tests hold the display's own output to it, so the two cannot part unseen, and one curve
  for both would rewrite the shader's vectors and could move a picture by a rounding.
- A test's helpers copied within `apps/openmw_tests/mwrender/tracedterrain.cpp` and a few of the backend's fixtures: no fault, and each copy
  stands beside its use.
- `blockdecode.cpp` floors a colour's thirds: under one step of 255, in the interface alone.

# Plan

Whoever addresses an item deletes it. Each batch leaves the build and the tests green. **Upstream** marks an item in a file upstream also has:
the user said yes to both, and each is recorded in `.notes/UPSTREAM.md` as it lands. Batches 1 to 9 do not need each other; 10 comes before
11, and 12 is last.

Test paths are under `apps/components_tests/`, those of batch 5 under its `rtxtool/`, unless they name their folder.

## 1. The wait for the world

`components/rtx/renderer/`, `components/rtx/scene/materialtable.cpp`, `meshtable.hpp`, `apps/openmw/mwrender/rtx/`,
`apps/rtxtool/model/residencymost.hpp`

- [ ] `residency.cpp:1269-1321`, `rtxrenderer.cpp:658-768`: the lack is counted over every scene, so a doll whose texture has not stood holds the
  loading screen for up to 10 s. Confirmed by reading; how often it is met is not measured. → `SceneLack` on `HandedOver` and `SceneUpload`; the
  report loses its three counts; `lack()`, `standWhole` and `ResidencyMost::take` (`measurer.cpp:153`) read the upload's; the docs of `WorldLack`,
  `MissingResidents` and `framereport.hpp:119-124` follow. Test: two scenes, the view's texture arrived and not handed over, and the world's
  hand-over lacks nothing.
- [ ] `residency.cpp:1377-1390`, asked at `offscreentrace.cpp:115`: a map tile is redrawn until every scene has settled, the doll's among them. →
  `isSettled(SceneSlot, HoldTier)`. Test: a view's texture on its way, and the world settled.
- [ ] `viewschedule.hpp:67-78`, called at `rtxrenderer.cpp:763`: a covered frame skips a queued view for a flush that does not come. →
  `Follows`, on `ViewSchedule` alone. Test: a queued view that holds room, both ways, in `apps/openmw_tests/mwrender/viewschedule.cpp:140`.
- [ ] `rtxrenderer.cpp:514-517`, `:745-750`, `:1038-1043`: residency is opened by three copies of one sequence. → `openResidency`. The first
  always waits and hands no step.
- [ ] `materialtable.cpp:395-412`: a dropped material's layer run stays in `mArrived.mLayers`, so one range can be copied twice. The bytes agree,
  so no picture is wrong. → `std::erase` it before the release, asserted beside the mask's in `rtx/scene/scenedesc.cpp`.
- [ ] `meshtable.hpp:170`: a private `SharedIndices` hides `Rtx::SharedIndices`, used at `:82`. → `HeldIndices`.

## 2. The lamps' shadows on glossy surfaces

`components/rtxvulkan/shaders/lib/`, `trace/direct.comp`, `trace/denoise/`, `components/rtx/shaders/gbuffer.h`, `storageformat.h`

- [ ] First, the missing test in `rtxvulkan/trace/visibility/specular.cpp`: `GlossyFloor` as a dielectric with the blocking square of
  `shadow.cpp:795-801`. Four runs of one lamp each, summed, against the raw mean of many frames with all four, over `Channel::Lamped` times
  `Channel::LampedShare`, put together as the composite does. It fails today. The bound comes from the frames' own spread.
- [ ] `lib/solid.glsl:91-118`, `:166-175`: the lamp is drawn by diffuse light plus highlight, and its ray read as the share of the diffuse
  light. Two equal lamps, the eye in A's highlight at four times A's diffuse light: with B blocked the share reads 0.83 for 0.50, with A
  blocked 0.17. Only surfaces with a specular map, mostly within a tile of a lamp's shadow edge. Confirmed by derivation and by script, not
  seen in a picture. → `HeldLamps`, `ShadowedLamps`, `lampedLight`, `Rg16`; `direct.comp:64`, `:173`, `:182-183` and the two readers follow.
- [ ] `gbuffer.h:266-271`, `solid.glsl:162-165`, `docs/architecture.md:1047`: say what the share is once it changes.
- [ ] Verify: `kernels` before and after on `direct`; `noise` on content with specular maps, still, strafing and after a cut; vanilla pictures
  must not move. If either fails, the fallback in the decision.

## 3. The merge workflow's agents

`.github/workflows/upstream.yml`, `.github/actions/agent-edits/`, `.github/actions/laid-out/`, `tools/omw/inert.py`, `lint.py`

- [ ] `agent-edits/action.yml:42`, `upstream.yml:371`, `:416`, `:562`, `:596`, `:992`, `:1038`: `omw format` and the merge driver run from the
  tree the agent edited, in the job that was handed the token. That the code runs is confirmed; that it reaches the token was not tried. →
  `merge`, `review` and `fix` commit what the agent left as it left it and bundle with git; `laid-out` and `fix-laid-out` format, merge master and
  bundle, through one composite action; `publish` and `push` need them. The merge driver's configuration leaves `review` and `fix`.
- [ ] `lint.py`: in a job that uses `.github/actions/agent`, no later step names `omw` or `git merge`, and a laid-out job names no `secrets.`.
- [ ] `inert.py:27-29`, `:70-79`: a mention or `Fixes #12` stays live between escaped backticks, after a short run inside a longer fence, in a
  fence indented four, or under an info string with a backtick. Shown by probe. → a line scanner by CommonMark's rules, table-tested.
- [ ] `lint.py:181-194`: the mapping form of `container:` passes unchecked. → match `image:` under it.

## 4. Remote runs

`tools/omw/remote*.py`, `main.py`, their tests

- [ ] `remote.py:253-264`: a dropped link reads as the run's end, and the folder of a harness that may still run is deleted. → `done`, `Lost`,
  `RunEnd`; `ServerAliveInterval` in the shared options.
- [ ] `remote.py:161-179`, `:235-253`: a second run takes the first's pinned clock for its own, loses it midway, and leaves it pinned for good; its
  copy changes the build the first runs. → the host's lock, in `prepare` and in the script before the clock is read.
- [ ] `remotewindows.py:34`, `:229-244`: ending the driver leaves the harness on the card, and two runs share one task name and one clone. → a task
  named for the run, its process tree ended before the task is deleted, and the lock. Try first on the host that a second `9> lock` is refused and
  that the harness holds the first once its shell is gone.
- [ ] `remotewindows.py:103-118`: the task leaves out `DisallowStartIfOnBatteries`, whose [default is
  true](https://learn.microsoft.com/en-us/windows/win32/taskschd/taskschedulerschema-disallowstartifonbatteries-settingstype-element), so a laptop
  off its charger may start nothing and be waited on for four hours. Not tried. → false, and `StopIfGoingOnBatteries` with it.
- [ ] `remote.py:184-265`: the Linux flow stands inside `remote()`. → `RemoteHost`, `LinuxHost`, `WindowsHost`, `RemoteLine`; `SSH` once; one
  `FakeHost` in the tests.
- [ ] `remote.py:235`: a shader or resource removed here stays on the host. → `--delete --exclude=*-driver-cache` for `resources/` and
  `rtxtool/`; a plain `--delete` would cost a cold compile a run.
- [ ] `remote.py:231`, `:326-348`, `remotewindows.py:189`: two hosts share one staging folder and one bundle. → a temporary one a run.
- [ ] `remotewindows.py:53-58`, `:92`, `:170`: `%` is lost in a batch file's `--env`, and a quote in a path breaks the PowerShell line. →
  `batch_quote`, `line_quote`, `_powershell_literal`.
- [ ] `main.py:292-295`: a failed captured command prints no reason. → print its `stderr`.

## 5. What a tour and a record say

`apps/rtxtool/`, `tools/omw/benchab.py`, `record.py`

- [ ] `model/tour.cpp:564-573`, `session.cpp:262`, `:429`, `measurer.cpp:119`: a leg that goes on from one that failed or was passed over is never
  staged, and its load is written down as its own hitches. → `followsMeasured`, `standsAt`. Test: a sequence whose stop before failed, was passed
  over, was measured, and was probed.
- [ ] `model/tourwatch.cpp:47-65`, `:145-147`: what pops in as a joined leg begins is not reported, though mid-leg it fails the tour. →
  `TourWatch::begin(stop, stands)`. Earlier tours that passed do not cover this.
- [ ] `model/benchrecord.cpp:88-102`, `:801-841`: the header leaves out the card, driver, build, shaders, upscaler, grass and content, so two
  records of different machines read as an A/B. → `premises.hpp`, record version 3, `benchab.py` by `shared`; split `benchrecord` as the layout
  says. `Rtx::Renderer` gains a one-line getter of the card and driver.
- [ ] `verbs.hpp:113-116`: a film is reported as measured. → `FrameUse`, `mKeepsFrames`.
- [ ] `standingnote.cpp:33-42`: a noted place loses `lamps` and `arms`, so the printed block reopens another picture. → copy the whole `Place`, then
  clear what `take` fills; the printed command names what it cannot carry.
- [ ] `model/runrecord.cpp:197-203`: the first place's compaction stalls fall inside the baseline. → a count in `Counters`.
- [ ] `model/benchrecord.cpp:885-887`: a camera that faced nothing prints no hit line. → `mHitPercentLeast`.
- [ ] `main.cpp:565-573`: a malformed value exits 1 where a usage error is 2. → `LineRefused`.
- [ ] `options.cpp:730-732`, `:889-892`, `plans.cpp:281-285`: help names four of eleven costs and omits `pop`; `--repeat` promises a measurement;
  `--accumulate` silently replaces `--repeat`. → `listFindingKinds(FindingVerdict)`; reword; refuse the pair.
- [ ] `instruments/cardwatch.cpp:16-32`: a sample may be counted once a process. Plausible: print the stamps on a device first, then count distinct
  stamps, or word the line as what it counts.
- [ ] Duplicates: `FileWriter`'s append → `Platform::AppendFile`; `wholeNumber` → `numberOf`; the two keepers of the longest frames → one
  `LongestKept`; `checkWeather` → `readWeather`.
- [ ] Tests: the test `plans.cpp:110-114`, `:351-355` compute their expectation with the code under test; `:514` has a loose bound; split
  `model/runrecord.cpp:155-475` (the test) and `plans.cpp:291-453` (the test); a `planTourOf` for the twelve copies.

## 6. The driver

`tools/omw/`, `docs/build.md`

- [ ] `deps.py:490-524`: a container's bootstrap removes this machine's formatter and type checker. Seen on disk. → `gersemi_dirs`, `mypy_dirs`.
- [ ] `fetch.py:41-50`, `deps.py:37-42`, `:233-253`, `:512-524`: `out/deps` has no lock. → `omw-deps.lock` around the fill, the hold, the switch and
  the prune, looking again inside. The switch is refused while another flavour's lock is held (`vcpkg_set(building)`).
- [ ] `formatting.py:26-43`, `tidy.py:169-173`: a name that matches nothing passes `format --check` and `tidy`. Shown by probe. → `tree_paths`.
- [ ] `benchab.py:111-149`: a row only the second side has is left out, so a pass a switch adds is absent from its own A/B. Shown by probe. →
  walk the union, and name what was left out.
- [ ] `perf.py:113-115`, `:158-159`: a failed `perf report` gives empty reports and exit 0. → let it fail.
- [ ] `build.py:272-279`: a new CMake pin does not configure again. → its folder's name in the digest.
- [ ] Delete `fetch.seven_zip`, `unpack_7z` and `normalize.ENABLED`; one owner each for `GLSL_HEADERS` and "which system is this"; a lint line
  holds `deps.yml`'s paths to `deps.SET_INPUTS`.
- [ ] `docs/build.md:80` promises a build without `omw` that needs `OMW_VCPKG_SET` and `OMW_NINJA`: say so. `cmake/Checks.cmake:48-49` explains
  `_UNICODE` by precompiled headers the tree does not use.

## 7. The game's side and the platform

`apps/openmw/mwscript/`, `apps/openmw/mwrender/rtx/`, `components/platform/`, `components/crashcatcher/`

- [ ] `visibilityrun.hpp:40-44`: a long global is read through a `float`, so a script's change from 16777216 to 16777217 is missed and
  2147483647 converts out of range. → return `double{ ... }` from each branch. Tests at both values; `FakeReads` answers `'l'`.
- [ ] `rtxsupport.cpp:13-14`, `:54`, `docs/settings.md:174`: `cache expiry delay` is declared the rasterizer's alone, and the ray tracer obeys it. →
  declare it honoured, delete `sChunkCache`, correct the document.
- [ ] `processlinux.cpp:177-178`: the directory's iterator throws where the function promises an `optional`. → `listFolder`.
- [ ] `linuxtext.cpp:327-356`, `crashimagelinux.cpp:193-212`, `crashpadmonitorposix.cpp:185-205`: three parsers of one file. → `ProcessStat::mParent`,
  `tracerPid`; `valueOf` once. `readProcessStat` stays `noexcept` and free of allocation. It then wants the twenty fields the kernel always
  writes, so `crashcatcher/crashimagelinux.cpp:56-92` (the test) states whole lines.
- [ ] **Upstream** `resourcesystem.cpp:65-77`: `arbitrate` writes `Platform::sleepUnlessStopped` again. The function is the fork's, the file is
  not. → `while (Platform::sleepUnlessStopped(stop, MemoryArbiter::sPeriod)) mArbiter.tick(...)`.
- [ ] Tests: one `emptyscenes.hpp` for the four copies of an empty `SceneManager` and the two of `NoDistance`; assert `noexcept` for the ten seam
  calls left out (`notePreloaded`, `poseForIntersection`, `windowResized`, `notifyWorldspaceChanged`, `awaitPresented`, `functionKey`,
  `reloadShaders`, `setLiveShaderReload`, `getUpscalers`, `createGuiPlatform`).

## 8. Content

`components/rtx/preprocess/`, `prepare/`, `image/`, `components/contentstore/`

- [ ] `texturehands.cpp:300-418`: a hand reads a whole file and then defers it, and a failed turn leaves the texels cached while memory is short. →
  `TexelsTurn`, `planFile`. Test: a deferred request reads nothing, a failed one leaves nothing cached.
- [ ] `store.cpp:509-522`: a store that cannot open an entry says nothing, and its chains are built again every session. → `noteReadFailure`
  unless the file is gone; assert the note in `contentstore/storelinux.cpp:89`.
- [ ] `filestamps.hpp:17-37`, `vfsstamps.cpp:15-19`, `headersources.cpp:33-36`: no stamp is a stamp of nought. → `std::optional`. The manifest still
  adds nought for an absent file, so no stored one moves.
- [ ] `texturehands.cpp:121-125`, `madelayout.cpp:15`, `chainpass.cpp:197`, `:236-242`, `conversionpass.cpp:313-319`, `nulldevice.cpp:42`: a chain's
  form is derived twice and its bytes six times. → `formOfHeader`, `chainBytes`.
- [ ] `contentpreparation.cpp:391-399`: a model that stood takes the manifest's exclusive lock. Profile a warm start with `--offcpu` first, and
  drop this if the wait does not show. → `nameStood`, `fileWalked`.
- [ ] `contentpreparation.cpp:575-577` tests one condition twice; `contentpreparation.hpp:20`, `:41` includes and declares `Image`.
- [ ] Tests: one `makeImageOf` in `rtx/support/image.hpp` for fifteen hand-made images; `RtxImageFactCacheTest` and the tests of
  `ChainAdmission`, `ContentCache` and `ChainPass` to files of their own; `BufferPool`, `KeptStamps` and `SourceIndex` from two threads.

## 9. The mirror

`components/rtx/mirror/`

- [ ] `cellstreamer.cpp:445-458`, `cellplacer.cpp:546-575`: indoors, every frame walks every held cell and grass placement to drop nothing, about
  2.9 MB a frame by the Repack's counts. Its time is not measured. → `dropSlots()` inside the `mAsked` block; `dropSlots(HeldGrass&)` returns where
  nothing is shown. Test: grass stood, one indoor walk, back outside without a read.
- [ ] `emitterresolver.cpp:99`: a sprite keeps its old wrap when only the wrap changes. Plausible: no content is known to do it. → `HeldSprite`
  keeps one `TextureUse` and compares it whole.
- [ ] `cells/held.hpp`: twelve types in one file. → the layout above; `tracedterrain.hpp` forward-declares `HeldCell`; `contentmemory.hpp` moves to
  `cells/`; one `noteTurn` for the row written at `cellplacer.cpp:358-362` and `:532-536`.
- [ ] `statesetanimator.cpp:122`: a branch that cannot be taken. → an assert. Four unused includes of `specularlayout.hpp`.
- [ ] Tests: `support/fakecontent.hpp`, then `cells/cellstreamer.cpp` split by the type tested; one `fillRing`; `MaterialsAhead` with a read held on
  a second thread.

## 10. The backend

`components/rtxvulkan/`, `components/rtx/renderer/rendereroptions.hpp`

- [ ] `instance.cpp:134-138`, `device.cpp:107-108`, `:142`: where the loader and the driver spell the maintenance extensions differently, present
  fences the device has are lost. No such pair is known. → every spelling the loader offers, then `settleOptions`. Test: nine rows over KHR, EXT
  and both, for the instance and the device.
- [ ] `framering.cpp:230-267`: a report nobody collected can span a picture being written. No caller reaches it. → `isPictureOwed`, asserted, with
  `expectAssertDies`.
- [ ] `contentarena.cpp:89-118`, `device.cpp:299-315`: a throw on exhausted memory ends in an assert that names itself. Debug only, plausible. →
  give the untaken blocks back, and mark idle before the first wait.
- [ ] `bottomlevelstore.cpp:72-99`, `:285-308`, `memorypricing.cpp:72-104`, `sceneacceleration.cpp:269`, `:470-507`: the size query is written four
  times. → `sizesOf`, `describeBottomLevelBuild`.
- [ ] `vulkanrenderer.cpp:123-192`: the root brings DLSS up by name. → `UpscalerHost`.
- [ ] `rendereroptions.hpp:88-97`, `rtxrun.cpp:47`, `:97`: two diagnostics named for vendors in the core. → one `mBreadcrumbs`; the backend decides
  that the cheap record is always on.
- [ ] Delete: `Requirements::mOwn` and its query, `Image::getMemoryBytes`, `getMemoryAlignment`, `OwedGrowth::isUnowed`, `BlockRun::getStride`,
  `TextureArray::getSideLimit`, `SceneAcceleration::getBottomLevel`; `TextureCost` becomes three functions.
- [ ] `groundcompositepass.cpp:96`, `wavepass.cpp:88`: a transfer-destination usage nothing needs since the blits went.
- [ ] Tests: `RendererTest` gives interface textures and view scenes back in `TearDown`, where a failed `ASSERT` now ends in an abort at teardown
  that hides the rest; `drain()` for 22 copies; `forEachShippedModule` for five; `RtxTextureArrayTest` owns its set-up; `frames.cpp:239` asserts
  three reports apart.

## 11. The device's four folders

`components/rtxvulkan/device/`, after 10

- [ ] Three includes look unused: `buffer.cpp:8`, `:11`, `image.cpp:13`. One compile each settles it.
- [ ] `result.cpp:13`: `checkVk` asks the device for its fault, so `result` names no diagnostics.
- [ ] `memory.cpp:18` → `buryMemory`; `image.cpp:299`, `:379` → `readImage`, `readImageFloats` and `makeStandIn` in `queue/imageread`.
- [ ] Move the files as the layout says, and add a `FolderOrder` to `rtx/sourcetree.cpp:625` with the reason `device.cpp` stands at the root.
- [ ] Delete the entry in `.notes/todo.md`; `docs/architecture.md` takes the order and its reason.

## 12. Comments, dead code and shared fixtures

Last, once names have stopped moving

- [ ] `tools/omw/lint.py`, a check `doc-names`: every `` `Type::member` `` in a comment of the fork's whose type `apps/` or `components/` declares
  names a member of it, of a base or of what it aliases. Table-tested.
- [ ] Correct what it finds, and what it cannot see. The lists stand in the source by place: `rtx/scene/mesh.hpp:206`, `view/offscreentrace.hpp:79`,
  `renderer/framespend.hpp:20`, `:94`, `renderer/memoryreport.hpp:40`, `:79`, `rtx/shaders/gbuffer.h:83`, `scene.h:376`, `:1224`, `look.h:290`,
  `:1171`, `visibility.h:172`; `mirror/shading.hpp:60`, `:68`, `chainkeys.hpp:43`, `chainkeys.cpp:37`, `sceneextractor.hpp:380`,
  `sceneextractor.cpp:424`, `materialresolver.hpp:77`, `statesetanimator.hpp:196`, `:213`, `meshreader.hpp:46`, `cells/held.hpp:199`, `:228`,
  `:350`, `cellplacer.hpp:273`; `rtxvulkan/device/requirements.hpp:41`, `:106`, `requirements.cpp:185`, `memory/contentarena.hpp:25`,
  `owedgrowth.hpp:13`, `slottable.hpp:130` (an assert that does not stand there), `formats.hpp:179`; `texture/groundcompositepass.hpp:22-44`,
  `texturearrival.hpp:50`, `:65`, `texture.hpp:177`, `:232`, `:343`, `memorypricing.hpp:11`, `frame/framestep.hpp:12`, `display/displaychain.hpp:118`,
  `bloompass.hpp:71`, `gui/guitextures.hpp:51`, `:136`, `upscale/dlssupscaler.hpp:157`, `scene/sceneacceleration.hpp:308`;
  `myguirtx/paintedmirror.hpp:24`, `slottexture.hpp:79`; `mwrender/rtx/rtxrun.hpp:106`; `platform/gpuwin32.cpp:5`; in `rtxtool`,
  `model/benchrun.cpp:79`, `:106`, `measurewindow.hpp:55`, `benchrecord.hpp:227`, `:297`, `tourwatch.hpp:183`; in the tests,
  `memory/memory.cpp:372`, `:595`, `frames.cpp:329`, and in rtxtool's own, `compare.cpp:214`, `:279`, `model/benchrecord.cpp:154`,
  `options.cpp:485`; and by the script: `rtx/scene/refusal.hpp:46`, `rtxvulkan/display/bloompass.cpp:65`, `scene/bottomlevelstore.hpp:151`,
  `shaders/lib/bindings.glsl:468`, `geometry.glsl:206`, `shaders/shared/tone.h:74`, `trace/denoise/atrouslevel.glsl:73`,
  `texture/groundcompositepass.hpp:44`, `upscale/dlssupscaler.hpp:121`, `upscaler.hpp:84`; `rtxtool/cameradriver.cpp:415`, `session.cpp:490`,
  `stopwriter.cpp:259`; reworded, `mwrender/rtx/viewschedule.hpp:68`, `:85`, `mirror/sceneextractor.cpp:56`; in the tests,
  `rtx/mirror/cells/cellstreamer.cpp:1580`, `mirror/extractor/particles.cpp:483`, `rtx/scene/scenedesc.cpp:560`, `:2021`,
  `rtx/support/fallbackseed.cpp:131`, `rtxvulkan/pipeline/tracepipeline.cpp:115`, `trace/visibility/fog.cpp:1420`.
- [ ] **Upstream** `components/platform/platform.hpp:6`: `init` also tunes the heap, on both systems.
- [ ] `lib/fog.glsl:85`, `:176`: `FogSources::mSunlit` is never read. → delete it.
- [ ] `upscale/fsrcallbacks.glsl:407-414`: `LoadNewLocks` is compiled by no pass. → keep it, and say there that the file holds the SDK's whole set
  so it can be compared with the next one.
- [ ] Shader tests: `SpecularWall` in `light.cpp` for three copies (`:2197`, `:2278`, `:2367`); `addFourLamps` in the visibility fixture for
  `specular.cpp:68`, `shadow.cpp:802` and `pane.cpp:62`.
