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
3. **Shared places on a host have no owner.** `out/deps`, a remote host's GPU clock, its scheduled task and the libraries' staging folder are
   each changed by several runs at once.
4. **Absence and failure are written as ordinary values.** A stamp of nought, a hit share of nought, an SSH status of 255, a file name that
   matches nothing, an empty `perf` report: each reads as a normal answer.
5. **One fact is written by hand in several places.** The bench header's two lists, the acceleration structure's size query, a chain's bytes,
   the help's list of findings, the opening of residency, and about forty doc comments that name what has since moved.
6. **Some files hold several owners' work.** `device/`, `cells/held.hpp`, `benchrecord` and `remote.py`; the first is the backend's one real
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

Device::Device
├─ settleOptions(options, taken, given)                   then the feature chain, each structure once
└─ checkVk(...)                                           the device words its own fault
```

## Module layout

```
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
- **A held lamp's ray takes its share of the light over its odds off the lamps' share, which a draw may put below nought.** The mean over the
  draws is then the ratio estimator's one shadow term ([Heitz, Hill and McGuire
  2018](https://research.nvidia.com/publication/2018-05_Combining-Analytic-Direct)) whatever weights drew the lamp. The channel stays sixteen bits,
  over a span of fifteen on a frame whose surfaces can have a lobe. Refused:
  - a bounded share with a scale a pixel, this plan's first design: the shadow filter averages neighbours whose scales differ, so a lone lamp's
    shadow is lit around where its highlight would stand;
  - weighing the ray's answer and clamping it to one, which is as biased as before;
  - drawing by the diffuse light alone, which makes a highlight a firefly;
  - a second lamp and ray on glossy pixels, exact and dearer, which nothing measured asked for.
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
  reworded; the rest are out of date. Refused: a test, whose own limit is a second;
  correcting them once, since moves will leave more; and Clang's
  [`-Wdocumentation`](https://clang.llvm.org/docs/DiagnosticsReference.html#wdocumentation), which checks a parameter's name and no
  backticked member.
- **Two of the fork's own lines in upstream's files change** (the user's yes): `ResourceSystem::arbitrate`'s wait and `Platform::init`'s comment.
  Refused: leaving the wait written twice, and a comment that says less than `init` does.
- **Fences and code spans are read by CommonMark's rules** ([0.31.2](https://spec.commonmark.org/0.31.2/)). Refused: neutralising text inside code
  as well, which shows the marks to a reader.
- **A run on Windows says that it started.** Its task's script writes a file before anything else, and a run whose host answers and has none
  after a minute is refused. Refused: asking `query user` or `tasklist` whether somebody is logged on, whose words are the host's language,
  whose answers took minutes there, and which know nothing of a battery setting.

- **A member a header initializes is made by a named function, and the gate refuses a lambda there.** MSVC numbered the test content's lambdas
  by the source that included the header, seen in the objects' symbols, and the linker kept one definition a number. Refused: the fixture
  back in one source, which leaves the next header to find it again on Windows alone.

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

## Changed

- **The lamps' shadows on glossy surfaces** (batch 2): the share itself is held, over one span a frame, and no scale a pixel, so no `Rg16`,
  `ShadowedLamps` or `lampedLight`. A scale a pixel is read by neighbours of other scales, and lights a lone lamp's shadow. The missing test
  reads the summed light of frames after a cut: over a still eye the tile's list leaves no draw to weigh, and a sum of squares over the
  frame hides a few dozen highlight pixels.
- **The driver's dependency set** (batch 6): beside its lock, a set put in place dates its files now and every configure asks for it. Its
  headers kept their archive's dates, so Ninja built nothing again after a switch, and a folder whose stamp stood built against another
  flavour's set.
- **Preparation (8).** The warm start waited on two locks, not one: with the models that stood named after the join, every thread spun on
  `KeptStamps`' one mutex. Its table is kept in 64 shards too, and it answers the stamp kept where two threads race on a path. 0.34 s of a
  warm start over 46,000 jobs became 0.05 s.
- **The backend (10).** `UpscalerHost::getDlss` answers a reference, asserted, as a run that chose DLSS always has it; the queue is marked
  idle in `~Device` and not before the first wait, which the mark would have made no wait at all; `drain()` stands for the loops alone, as
  the asserts that a report came back are each a statement of their own.
- **The device's folders (11).** `recordImageRead` left `Image` too, as it counts into the pool's traffic; the device answers `describeLoss`
  and `describeStall`, one for each report `checkVk` and `checkVkWait` write. The tests of what the shaders' shared headers compute stay at
  the root of the tests' `device/`.
- **Comments, dead code and shared fixtures (12).** `addFourLamps` stood in the visibility fixture already, an earlier batch's.
  `gpuwin32.cpp` keeps `<Windows.h>` and says why, as `userhomewin32.cpp` does.

- **The shared test content (9).** Its models are made by named functions, as two tests failed on Windows with the lambdas moved into a header
  as they stood. The two other headers that made a member so, each with one lambda and no fault, changed with it.

## Declined

- **A card's sample counted once a process** (batch 5): with two processes on a card, the driver stamped each 200 ms sample for one of them
  and none for both, so nothing is counted twice, and the other vendor's kernel keeps no samples.
- **One owner for which system this is** (batch 6): `depsset.py` asks `/etc/os-release` in its own two lines, and is itself an input of the
  set's digest, so merging them with `package.needs_container` would name a new dependency set, hours to build and publish.

# Plan

Every item is done, changed or declined, as said above.
