# The ray tracing renderer

How the ray tracer fits into OpenMW: its layers, who owns what, how a frame is made, and the decisions behind each,
with what was refused. The headers hold the detail and `docs/research/` the measurements; a change that keeps the
shape does not change this file. The tree's own words (walk, stand, hand over, hold, slot, run, ring, epoch) are in
[`components/rtx/GLOSSARY.md`](../components/rtx/GLOSSARY.md).

## What the fork is

Upstream OpenMW stays the host engine: cells, references, physics, scripts, animation, weather, GUI logic. The ray
tracer draws the whole picture: visibility, shadows, direct and indirect light, sky, water and fog. Both renderers stand
behind one interface in one binary, but the game starts the ray tracer alone; the OpenGL renderer stays built so
upstream's code merges as it stands, its code upstream's but for what `.notes/UPSTREAM.md` lists. The player's settings
are in [`settings.md`](settings.md).

The target is NVIDIA Turing and AMD RDNA 2 and later, through Vulkan's ray tracing. The light is filtered by the
renderer's own denoiser under AMD's FSR, or by NVIDIA DLSS Ray Reconstruction where the card and the player's library
allow. Vanilla textures reach the trace as they were painted; a PBR replacer's companion maps reach the trace, and a
vanilla scene draws the same whether or not the renderer reads them.

## Layers and libraries

Each layer knows the layer below it and never the one above.

```
apps/openmw                      the game
  │  MWRender::Renderer          the seam          (apps/openmw/mwrender/renderer.hpp)
  ├── GlRenderer                 upstream's rasterizer, gathered behind the seam
  └── RtxRenderer                the game-side owner (apps/openmw/mwrender/rtx/)
        │  Rtx::Renderer         the core's interface to a backend
        ├── components/rtx       the core: what the scene is; no graphics API, no game headers
        └── components/rtxvulkan the backend: everything true of Vulkan

Beside the stack:
  components/contentstore        what is derived from the content, kept across sessions
  components/myguirtx            MyGUI's backend over Rtx::GuiRenderer
  components/crashcatcher        the crash catcher: a Crashpad monitor process
  apps/rtxtool                   the harness: drives a real game headless
```

A Vulkan fact in `components/rtx` or `apps/openmw` is a bug, and the link lines keep it out: the core has no Vulkan
header on its path, and the backend reaches Vulkan privately through volk, which loads the loader at the first instance,
so the game starts on a machine without one and says what is missing. Two places create a backend: `RtxRenderer` and
the harness. OpenSceneGraph stays the content loader: the scene arrives as an `osg::Node` graph.

## The build

`./omw [flavour] <verb>` is the one command line over the CMake presets (`build.md`).

- **A shader's arithmetic is the build's**: every float operation the Vulkan specification leaves open is pinned and
  nothing is fused (`spirv/spirvpin.hpp`), so every compile of a module computes the same frame, at about 4% of the
  frame (`research/2026-10-22-pinned-arithmetic-cost.md`). The structures both
  languages read are headers that compile as C++ and GLSL, and each module's interface is held to the C++ beside it at
  load (`spirvinterface.hpp`).
- **The game's shaders are compiled into it** as word arrays, as ANGLE compiles its internal Vulkan shaders in, so no
  shader file is installed or read at a start; the harness's and the tests' sets stay folders in the build tree.
  Refused: `#embed`, which MSVC lacks; an assembler's `.incbin`, a second route; the with-source sets compiled in, too
  large to compile again at every shader edit.
- **What a start would compute from no content is made by the build** (the blue noise, the fog's field, the specular
  albedo's table), each held to its maker by a test.
- **One program for every step the build runs** (`openmw-rtx-build`, a verb a step), as `llvm-tblgen` is one generator
  with a backend a table. Refused: a program a step; two programs, which saved seconds on rare edits.

## The seam: `MWRender::Renderer`

The one interface the game talks to. Read its header first.

- A pure virtual is a question both renderers answer; a default body is an empty answer one has no work for.
- **Nothing below the seam is abstracted**: contexts, swapchains and acceleration structures belong to one renderer. The
  game is never handed one renderer's mechanism, but for upstream callers that cannot change, which get null.
- **The ray tracer is the one renderer started**: any failure, `Rtx::Unsupported` included, ends the start in the fatal
  error box.
- **The world is attached as an object** (`WorldAttachment`), whose end detaches once, held as `RenderingManager`'s last
  member so a throwing constructor detaches too; the attach carries the engine's unref queue, so a crossing's last
  references drop off the frame thread.
- **One presentation** (`Misc::Presentation`): each renderer draws at `[Video] resolution` and shows it scaled into the
  window; the GUI, the projection, the pointer and Lua read the frame from it.
- **A request answers its own refusal** (`functionKey`, `reloadShaders`, `setLiveShaderReload`): the call does the work
  or says why not, so a renderer cannot both decline a request and take it. Modes and settings keep `RenderSupport`'s
  declaration, which the settings window and the launcher read to offer only what is honoured. Refused: a
  post-processor accessor carrying the reason beside the null, which reaches its 29 upstream callers.
- **The frames are paced by `FramePacer`, which the renderer holds**: deadlines a period apart, as upstream's limiter
  schedules, held by SDL's precise delay, and the host's clock and limit given in `RendererSpec`, so no renderer
  stands without them. Refused: the engine owning the pacer, which threads it through upstream's `WindowManager`,
  `LoadingScreen` and `RenderingManager`; the traversal root, the resources and the screenshot writer in the spec too,
  which reorders upstream's `Engine::prepareEngine`.

The game describes each frame as a `SceneFrame` in the content's own numbers; `FrameDescriber` collects the fork's facts
so `RenderingManager` stays upstream's. Pictures away from the eye (the local map, the doll, the world map) are seam
types too (`OffscreenView`, `SubjectView`, `MapOverlay`).

## The game-side owner

`apps/openmw/mwrender/rtx/`. `RtxRenderer` drives each frame itself, with no viewer and no cull, through a phase state
machine every entry point asserts. `WorldMirror` mirrors the scene graph into the core's scene each frame and runs the
cell ring; `SkyReader` turns the game's sky into the core's `WorldReading`; `ViewQueue` and its views make the pictures
in the interface.

- **Two hosts, one renderer**: a played session and a harness run reach it through one record (`RtxSetup`), the host
  answering per frame what to sample, keep and report. `RtxSettings::derive` is the one derivation of the settings; the
  core reads none.
- **Settings apply at the next frame** (`PendingSettings`), so a rebuild that fails is reported there. Refused: a
  rebuild inside the settings window's call, whose failure ended the process.
- **World events take one phase rule** (`expectWorldEvent`): between frames or from the run's hook.
- **Jumps are told by stable identity** (`SceneUtil::StableIdentity`). Refused: the node's address, which a new node can
  reuse.
- **A played session's frame times are a histogram**, the worst kept exactly, logged at each cut and at the end.

## Loading

What the game reads from files (`components/resource`), changed for the handheld's memory and the preloader's re-reads
(`research/2026-11-15-content-reads-and-host-memory.md`), kept in the fork by the user's decision.

- **One load a key in flight** (`BudgetedObjectCache::getOrLoad`): every thread that asks while a load runs takes its
  value or its exception, as Go's `singleflight` does. Refused: a lock over the whole load, which serialises every
  thread behind the slowest file.
- **An archive is opened once and read by position** (`Platform::File::readAt`), each entry's stream keeping its own
  position over the shared handle. Refused: a memory map, whose file-backed pages count against a handheld's memory.
- **What is read from files is kept by a byte budget, least recently used first** (`Resource::CacheBudget`), across the
  template, NIF, image, shape and keyframe caches; an entry anything holds stays. Refused: a longer `cache expiry
  delay`, still unbounded; a fixed share a cache, as Unreal splits its pools, which is wrong for some content.
- **The budget is derived, and again every second**, from what the system leaves the process, so whatever else takes the
  memory leaves the caches that much less, as a browser's memory-pressure signal does. No setting, so no default that
  is wrong on some machine. Refused: a figure read once at startup.
- **What the system leaves the process is less what of the process is in swap** (`Platform::availableMemory`): the
  kernel counts the memory it freed by swapping the process out as available, so a budget read off `MemAvailable`
  alone grew by what it pushed out, and pushed out more; the handheld's repack held a cache budget of 4.5 GiB beside
  6 GiB swapped. Windows states no figure of what it paged out apart from what nothing touched, so its room stands as
  the system states it.
- **The heap's free memory is the caches' room, and an evicted value dies off the lock and off the frame**
  (`CacheBudget::derive`, `Platform::heapHeld`): what the heap took and holds free is the process's own to take again,
  read twice a minute through glibc's `malloc_info`, the one report every glibc writes, since
  `mallinfo` wraps past 2 GiB and the release builds' glibc has no `mallinfo2`; on Windows nothing, whose one
  figure, `HeapSummary`, walks the heap under its lock, 1.2 s a second on a 2.5 GiB heap. The worker that derives the budget
  destroys what was evicted, where upstream had put its own expiry. Refused: a trim on a timer, which walks every
  arena to give back what should never have entered one.
- **Between two reads of the heap its free memory is carried by the caches' own flows** (`Resource::SystemSampler`,
  `CacheBudget::takeFlows`), by the user's decision: it rises by what the caches destroyed, less what the system's
  figure rose by, and falls by what they took in. What an eviction frees into the arenas is in no other term, so
  under a heap figure half a minute old the budget fell by every eviction and the next tick evicted for it again.
  Refused: the heap read every second, 11 ms a read on the handheld's Repack heap with every allocating thread
  waiting; the figure as it was, which no read corrects for half a minute.
- **A read of the system's memory that failed is not a system that states none** (`Platform::MemoryUnread`): the last
  figure stands, where the caches and every budget beside them stood unbounded until the next read.
- **No insertion waits on an eviction's destructors** (`CacheBudget`): one lock is held by the thread that looks for
  room, which an insertion only tries, and another, shared, by a look and by the destruction of what was evicted.
  A look asks each cache once and again only the one it evicted from, and a cache of nothing but held entries once
  a tick. Refused: one mutex over the look, the eviction and the destruction, which a miss on the frame's thread
  waited out.
- **What a hand gives back is dropped by that hand** (`BudgetedObjectCache::removeFromObjectCache`): the texels are
  free when it trims the heap after them. Refused: the removal kept for the arbiter's tick, as an eviction is,
  which stood a second in no budget; no remover is the frame's thread.
- **A cgroup's pages of files are room, active and inactive both, under the lower of `memory.high` and `memory.max`**,
  as the kernel's `MemAvailable` counts both lists the system's to give, and past `memory.high` the kernel reclaims
  before it throttles ([cgroup v2](https://docs.kernel.org/admin-guide/cgroup-v2.html)). Refused: `inactive_file`
  alone, as `docker stats` subtracts it, which reports what a container uses where this asks what it may still take.
- **A large buffer never reaches an arena, and the arenas are four** (`Platform::tuneHeap`): the mapping threshold is
  pinned at 1 MiB, which turns glibc's own adjustment of it off (`mallopt(3)`), so a large block is given back whole
  whichever thread frees it. The setting that left the heap least free on both machines' Repack tours, and took
  0.86 GiB off the handheld's most (`research/2026-11-17-handheld-allocator-tunables.md`); `GLIBC_TUNABLES` naming the
  allocator overrides it. Refused: the 256 KiB and 4 MiB thresholds, which left more free; huge pages off, which
  swapped a GiB more; a second allocator, proposed only while the heap holds more than a fifth of what it took free.
- **A stream reads a request past its buffer straight into the caller's memory**
  (`ConstrainedFileStreamBuf::xsgetn`), as libstdc++'s `basic_filebuf` does. Refused: a larger buffer, still two
  copies of every byte; positioned reads for the renderer beside the game's streams, two routes to one file.
- **An entry states its own bytes**, shared bytes in the one cache that owns them, as Unreal's `Exclusive` resource size
  counts. **The order of use is a stamp**, the clock algorithm's second chance for a held entry.
- **An entry's bytes are what it takes of the heap** (`resource/entrybytes.hpp`), by the user's decision: its data by
  its own arithmetic, as Unreal's
  [`FResourceSizeEx`](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FResourceSizeEx) is
  filled a type at a time, and the objects that hold it by the block the allocator gave each
  (`Platform::blockBytes`), as Firefox's
  [memory reporters](https://firefox-source-docs.mozilla.org/performance/memory/memory_reporting.html) ask the
  allocator and compute no size. The caches stated 64% of what their loads held on the Repack, a `.kf` file's bytes
  for keys 4.5 times as large, and state 97% with the three decisions below
  (`research/2026-12-04-repack-heap-by-owner.md`). Refused: the keyframes
  and the shapes alone, half of what went unseen; allocations counted around a load by a counter a thread, as
  Unreal's
  [Low-Level Memory Tracker](https://dev.epicgames.com/documentation/unreal-engine/using-the-low-level-memory-tracker-in-unreal-engine)
  tags a scope, which replaces the binary's `operator new` and Bullet's allocator, a count at every allocation,
  and is a diagnostic where Unreal ships it.
- **A template's count leaves out the lists its nodes and drawables keep of each other** (the user's decision): a
  node's parents, a group's children and a geometry's primitive sets, at most 2.2 MiB of the 242.3 the templates
  of a Repack first stop held, where the caches together state 97% and no eviction moves for a hundredth
  (`research/2026-12-04-repack-heap-by-owner.md`). Refused: the parents and the primitive sets counted by their
  lists' room and the children left, exact for two lists and silent on the third; the children by their number,
  since `osg::Group` shows no room of its list; an accessor added to OpenSceneGraph for it.
- **An object of an entry states what it holds past its own block** (`Resource::HeldBytes`, the user's decision):
  a controller its key lists, an emitter the placer, shooter and counter no interface of its base reaches, a
  deriver's user object what it derived, asked of every node, drawable, callback, user object and particle operator
  the count meets, as each of Firefox's classes has its `SizeOfExcludingThis`; an object it owns that the count
  cannot reach it states whole (`Resource::wholeBytes`), as their `SizeOfIncludingThis`. An `osg::Object` is
  counted with its name (`Resource::objectBytes`), 0.41 MiB of the Repack's templates, and `blockOf` refuses one,
  so no count states a graph object's block and forgets its name. Refused: the count reading
  an emitter's parts through accessors added for it, a type's contents listed in the count. What two objects
  of one entry share by a reference count is stated once (`Resource::SeenBlocks`), as Servo's
  [`MallocConditionalSizeOf`](https://github.com/servo/servo/blob/main/components/malloc_size_of/lib.rs) measures
  an `Rc` "only if it hasn't been seen before"; what two entries share is the one's that Servo calls the primary
  reference: a NIF model's key lists are its template's, which holds them once the file is let go, and a COLLADA
  model's keyframes its template's, whose keyframe entry holds clones that share them. Cost: the NIF file's entry
  still counts those keys at their bytes in the file, a fifth of them twice. Refused: a table of the NIF record
  types that hold keys, read where a template is built, which misses a type until it learns it and leaves
  osgAnimation's uncounted; a list's reference count (`use_count`), which says that it is shared and not by whom.
- **A tree is counted a node a value, by what its library asks of the allocator for one**
  (`Resource::treeNodeBytes`, the user's decision): text keys, a keyframe entry's map of controllers by name, a
  controller's set of texture units, 0.65 MiB of the Repack's first stop. A node's type is the library's own, so a
  tree of the same kind with a counting allocator is given one value, once a kind. Refused: the node modelled, as
  Chromium's
  [`EstimateTreeMemoryUsage`](https://chromium.googlesource.com/chromium/src/+/main/base/trace_event/memory_usage_estimator.h)
  models libc++'s, 32 bytes for libstdc++'s 40; the heap asked of the probe's block, which glibc gives sixteen bytes
  larger where it meets a chunk it will not split, for every node of the kind; `SceneUtil::TextKeyMap` flattened
  into sorted vectors, upstream's type rewritten for a count.
- **What `std::make_shared` made is not counted** (the user's decision): a controller's function and source, a
  keyframe controller's time, and the counts ahead of a key list, the first two 0.16 MiB of the 550 the caches held
  at that stop.
  The object stands inside a block of the library's making, which neither its type nor the allocator states from
  a pointer to it; Servo asks the allocator for the enclosing block
  ([`malloc_enclosing_size_of`](https://github.com/servo/servo/blob/main/components/malloc_size_of/lib.rs)), which
  glibc and Windows' heap do not answer. Refused: the block modelled, a guess beside figures that are none;
  upstream's `make_shared` calls made plain `new`, a second allocation each for a count.
- **A skinned or a morphed drawable makes the geometries it poses into at its first cull**
  (`SceneUtil::RigGeometry`, `MorphGeometry`, the user's yes), and an intersection before one reads its source,
  the bind pose the copies held. Each deep-copied its source's vertices, normals and tangents twice where it was
  given the source: in a template, which nothing culls, and in every instance under a renderer that skins on the
  device, 23 MiB of the Repack's first stop and 74 over its land. Upstream's note on the class lists the
  "useless mGeometry clones in template RigGeometries", and osgAnimation's software skinning prepares itself at
  its first use (`RigTransformSoftware`). Cost: an instance's first pose allocates, on the frame that first draws
  it under the rasterizer and on the frame a ray of the game's first reaches it under the trace
  (`Rtx::DrawablePoser`). Refused: an accessor through which the count states them, which keeps the bytes.
- **OpenSceneGraph is told of one graphics context** (`MWRender::Renderer`'s constructor): every drawable, buffer
  object and texture keeps lists a context each, made 32 long unless told and grown at the context that asks
  (`osg/buffered_value`,
  [`DisplaySettings`](https://sources.debian.org/src/openscenegraph/3.6.5%2Bdfsg1-9/src/osg/DisplaySettings.cpp)),
  and a window draws through one under either renderer; the 31 slots nothing asked were 12 MiB of the Repack's
  first stop. Refused: counting them, which OpenSceneGraph shows through no interface.
- **What the game builds from memory keeps the timer**: the land, the chunks, the physics instances, the materials.
- **A model holds a texture's header, not its texels** (`Resource::ImageHeader`): where the renderer reads texels itself
  they are read through the header when wanted and let go of once the device has its copy, as Unity's textures that are
  not readable drop their host copy (`research/2026-11-16-texture-uploads-and-host-memory.md`). The textures the game
  hangs on a model at run time, the enchanted glow's sheets and an effect's particle texture, are held the same way,
  and the preparation reads them from a list, since no template states one
  (`research/2026-12-04-flipbook-frames-and-the-preparation.md`). Refused: freeing a shared image's texels in place,
  which every reader would race; an image with its texels for what is hung at run time, read on the game's thread at
  each first hang.
- **A file is keyed once, where its texels are first read** (`Rtx::ImageDerivation`, `Rtx::FileKeys`): the image
  manager hands a renderer the texels before it makes the header, and the header is made carrying the file's key, a
  hash of its levels as described, and every fact a material asks, read in one pass keyed from the file's key
  (`FileFactsPass`), never written again, so any thread reads it without a lock. A chain the store holds whole then
  comes back with no read of its file, and no fact reads one. As
  OpenSceneGraph hooks a read through its registry's `ReadFileCallback`, and as Unreal's derived data keys a texture
  by its source's hash taken at import. Derived on the loader's own thread through a pool of preprocessors, half the
  processors, a loader past them waiting (`Rtx::ImageDerivation`). Refused: a key a pass hashes from the texels each ask,
  which reads the file to key what the store holds; facts made at a material's first ask, which read the file again
  once the texels went; four fact passes, four entries a file, each read at its own ask, which the first read asks
  anyway; a preprocessor a thread (`thread_local`), global state no owner bounds.
- **A model's geometry carries its fold from where the model is loaded** (`Rtx::ModelDerivation`, `Rtx::ModelFold`):
  the scene manager hands each template to the renderer on its loader's thread, which finds each geometry's fold in
  the store or makes it and keeps it on the geometry, held there against the key of what it read, so the ring's
  reader takes it with no ask and a clone whose parts the game moves, as an actor's animation does, keys otherwise
  and folds itself, 86 shapes and 4.9 ms over the frames at `seyda-neen-ship` in the debug build. As Unreal's derived
  data rides its asset. Refused: the store's memory holding every shape for the frame, 222 MiB on the Fullrest
  Repack; a fold computed where a template is first read by whichever reader comes first, which a clone and its
  template would race to.
- **A file whose stamp stands is a header with no read of it** (`Rtx::SourceIndex`, `MWRender::HeaderSources`): every
  source texture's shape and derivation are kept by its path and its stamp in one file beside the store, so a session
  whose files stood as they were reads none of them to load a model, as Git's index answers a file whose stat stands.
  A file is stamped before it is read, and a record is filed only of a file last written two seconds before its
  stamping, FAT's tick and the coarsest a content folder's file system keeps (`SourceIndex::isSettled`): a write
  that follows the stamp inside one tick leaves the times as they were, Git's racily clean entry
  ([racy-git](https://git-scm.com/docs/racy-git)). Refused: Git's own test, the file's time against the index's,
  which an index written half a minute or a session after the stamp passes for every such file, and which a record
  carried into the next index passed for good; the records in the preparation's manifest, which the preparation
  lays whole while the loaders file as they read; a key of the file's bytes, which reads them.
- **A stamp is a file's size and both its times**, by the user's decision (2026-12-01), as Git compares a path's
  times and size and ccache trusts a file by its times, the change time among them
  ([racy-git](https://git-scm.com/docs/racy-git), [ccache](https://ccache.dev/manual/latest.html#config_sloppiness)):
  a copy or an extraction restores a modification time and cannot restore a change time. Refused: the size beside
  the modification time alone, which block files of one side and format share. It costs one virtual in upstream's
  `VFS::File`.
- **Texels read through a header are held to it where they are read**: one check at the one boundary, as
  `openImage` refuses the manager's warning image. Refused: asserts past the read, on data the world supplies.
- **A chain holds sixteen levels at the most, a side of 32768** (`sChainLevelsMost`), and an image of a longer side
  is refused where it is described. Refused: `TEXTURE_SIDE_MOST` as the bound of what is described, which refuses a
  32768 file that stands today from its second level; a table sized to a header's word, which a crafted one sets.
- **A lease gives its place back** (`LeasedPool`), Core Guidelines R.1 and E.6. Refused: a take and a give around
  the work, which a throw between them left counted for good.
- **Refused in the loading, each looked at and left**: the preparation's loop on `Misc::Monitor::serve`, whose
  dispatcher answers a hand one of five things in one call that also assigns the job, a question and a take that
  split would be asked twice; `Misc::ByteBuffer` for the laid texels, whose zero fill is some ten milliseconds of a
  4096 map's make and makes a missed texel black in every run; the deriver inside `loadTemplate`'s `try`, since
  with the lease what `derive` still throws is an allocation's failure, thrown outside the `try` three lines above
  as well.
- **The source index and the manifest are one mechanism, and written as the session goes** (`Rtx::StampedRecords`,
  `RecordFile`, `RecordWrites`): a key's records by stamp, four a key, each aged out thirty days after a run last
  named it, in a file with its kind, its signature and a digest of the whole. A file is laid by the thread that
  filed into it once half a minute passed since the last, and written whole on the store's thread after every entry
  handed before it; a walk is filed in the manifest as its last chain ends. Only a filing starts a write: a day's
  first run names every record, and a file of all of them every half minute of a walk through a known world is
  megabytes written for nothing a kill would lose. Refused: a write at the owner's end alone, which a crash, a kill
  or a quit under the loading screen never reached; a journal appended a record at a time, a second format and a
  compaction for a file that is megabytes a half minute while a first preparation runs and nothing after.
- **Residency plans every texture, and the device stands what it is told** (`Rtx::Residency`, `ResidencyDevice`),
  by the user's decision: a texture rises to its want and comes down for the arena's cap, by its tier, the least
  protected and the most bytes lowered first, each to a floor of 64 texels a side, as Unreal's streamer takes a level
  off the textures it needs least. The backend chooses nothing: it stands an image in the slot it is handed. A lowering copies the
  shared levels on the device, a raise asks the feed for every level from the one it rises to, as an arrival does, by
  the user's decision, and what stood stays until the operation rides: one route through the feed, the pool and the
  device. Refused: the backend choosing levels as its pools allowed, which allocated before it freed and
  refused a bake or a composite for good at a full pool, and whose waits, moves and rest each held a part of one
  answer (the renderer's review, `.notes/review-rtx-renderer.md` at `a66d42e374`); a raise of the finer levels alone
  with the shared ones copied on the device, an operation of two sources for a quarter of a raise's bytes at the
  most.
- **A raise and a lowering are held apart by two watermarks** (`Rtx::ResidencyPlan`), by the user's decision: the
  plan that fits the cap says what must come down, the same lowerings continued a chunk under it say what may rise,
  and a texture that stands stays between the two, as the kernel wakes its reclaim under a zone's low watermark and
  stops it above the high one ([Physical memory](https://docs.kernel.org/mm/physical_memory.html)). Only the rows the
  continuation reaches are held, the least protected. Refused: no raise while the plan stands within a chunk of the
  cap, which is every plan a lowering made, so the nearest texture waited behind the farthest; the demanded tiers
  from `Near` up let past that veto, which leaves the nearest content no hysteresis at all.
- **A want that fell lowers nothing while there is room** (`ResidencyPlan::keepCache`), by the user's decision: what
  a demanded texture stands finer than its plan is the cache's, as what nothing demands is, in the same share of what
  the demand leaves, the most protected first and the most lately wanted among them, and it goes before anything
  demanded comes down. Unreal keeps such levels unless told not to, `r.Streaming.DropMips` being "a debug option
  used to prevent keeping mips in memory even if the streaming pool allows it"
  ([Epic](https://dev.epicgames.com/documentation/en-us/unreal-engine/texture-streaming-configuration-in-unreal-engine)),
  and Unity "keeps higher-resolution mipmap levels loaded" where "there is spare memory within the limit"
  ([Unity](https://docs.unity.com/en-us/engine/current/manual/materials-and-shaders/textures/texture-loading/texture-streaming/introduction)).
  Refused: a level lowered to its want with room to spare, which came back as a read and an upload, 84% of a PBR
  tour's 37.8 GiB of uploads under an arena at 4.9 GiB of 12.9, and the same over a cell at a run as at a tour's
  flight (`research/2026-12-04-textures-raised-again.md`); a share of its own beside the cache's, a second number to
  tune; a longer hold, which a run outlasts at any length a player would bear, a cell being sixteen seconds of it.
- **A texture slot is room the content never reaches, and not a budget** (`TEXTURE_SLOTS`), by the user's decision:
  memory is residency's, and a slot is two descriptors, so the array holds seven times the most a Repack-sized land
  under a PBR pack names at thirty cells (`research/2026-11-24-texture-slots-by-reach.md`), laid out so no binding's
  offset grows with it, as bindless engines size their heaps. A take still refused waits for the table to make room,
  a slot freed or a file come to rest. Refused: 8192, which that land overflows; ground composites yielding their
  slots to files, which sums a distant cell's stack at every hit when the world is largest; a material retried each
  time a slot is freed, which missed what the cell ring adopts once and a file that rests.
- **A sprite's light bake is planned as one with its source**, made from it on the device at its level: a cap that
  holds one and not both lowers both. Refused: the bake planned after its source, which starved the bake beside a
  source that could have stood a level coarser for it.
- **Texels come from a feed, taken in the order asked** (`TextureFeed`, `TextureHands`): residency asks the levels it
  plans, the hands make or read them on their own threads, and a completion lands on the frame after the ones asked
  before it, so two processes stand one image on one frame; one for a tenant that left is dropped as it lands. A run
  that compares frames waits for every texel and block asked. Refused: a table of prepared images the uploader polled,
  whose arrivals landed in the order the threads finished.
- **A texture stands from the level its nearest user asks**, by the user's idea: distant land never loads its finest
  levels, and only the nearest cells load level 0. This is the shape of Unreal's streamer: a UV density per mesh, a
  scale per material texture, and the wanted level from the nearest user. Here the bound is the trace's own: every
  read takes the level its ray cone resolves, and a secondary cone is never narrower than the primary at the eye's
  distance. So a level finer than the primary ray's at that distance is never read, a shadow ray's cutout aside.
  Asks follow the hold chain, placement → material → texture (`MaterialTable::ask`): the walk's placements ask the
  finest, the ring's cells ask by distance in bands that double from a cell's size, one band nearer than their own
  (`CellPlacer::askByDistance`), and a holder that reads a texture itself asks level 0 (`ReadingHold`). A want that
  rises is taken at once, one that falls once it has stood half a second of the host's time
  (`Residency::sWantHold`), by the user's decision, so a step back and forth lowers nothing where the arena has no
  room to keep it: as `Rtx::HistoryLength` sizes a history from seconds after NRD's "maxAccumulatedFrameNum =
  accumulationPeriodInSeconds * FPS" ([NRD](https://github.com/NVIDIA-RTX/NRD/blob/master/README.md)). A fall that
  lowers nothing is taken at once, the texture neither standing nor having on its way a level finer than it: a
  row's first want and one that comes after nobody asked read as a fall from level 0, and a distant cell's textures
  stood whole for half a second, 2.3 of a PBR flight's 10.7 GiB of uploads
  (`research/2026-12-04-textures-raised-again.md`). Refused: a scan of the placements each frame,
  which the frame rule forbids; a feedback pass, which measures what a derived bound already states; thirty
  hand-overs of the row's scene, half a second only at sixty frames a second and spent in milliseconds under a
  loading screen's cover frames; a count of frames, a second at thirty.
- **A store kind is a number its folders keep, apart from a pass's place among the passes**
  (`Rtx::sStoreKinds`): a retired kind's version is nought, and the first start of a build the store has not met
  removes every entry of a version none of the builds kept makes, by its trailer, once
  (`ContentStore::Policy::mVersions`). Refused: kinds numbered by the passes' order, which moved every made chain to
  another kind when a pass before it went.
- **The store keeps the entries of the last two builds' versions** (`ContentStore::Policy::mGenerationsKept`), by the
  user's decision: the key holds the version already, so two builds' entries are right side by side, and an A/B of
  two trees sweeps nothing. Refused: one table of versions, under which each build deletes the other's at every
  switch; a sweep by age, which needs a use recorded at every read, as ccache rewrites a hit's time.
- **A made chain is handed over in a buffer of a bounded pool, read a segment at a time** (`Rtx::BufferPool`,
  `ContentPreprocessor::chain` into a pool): the store's entry is opened, its form's byte read, and its levels read
  by position into a pooled buffer from the first level the request asks, each segment's digest checked; the buffer
  goes back to the pool as the made image goes, the device having its copy. 256 MiB charged and free, by size class a
  power of two, so a hand-over allocates nothing once warm, as DirectStorage reads into a bounded staging buffer. A job
  whose slot left before it started is cancelled. Refused: a buffer allocated a read, freed on the frame's thread;
  reading into the staging memory, which is write-combined and which a digest would read back.
- **A request is admitted with the room its texels take** (`TextureHands::ask`, `pooledBytesOf`,
  `BufferPool::reserve`): the most any form of its chain takes from the level asked is reserved where the request is
  asked, in the order asked, so no thread ever waits on the pool. A request with no room is refused, charged nothing,
  and closes the room to those behind it in the hand-over, so it is asked again first and never passed for ever by
  smaller ones. **Every request, a file whose own chain stands among them**, by the user's decision: it reserves a
  credit of its bytes that buys no buffer, and texels widened for the upload are laid in a pooled buffer, so one bound
  holds everything in flight; a completion holds its file or a buffer, never both. Completions leave in the order
  asked, each holding its room until it is given back to the feed, which destroys it on a hand
  (`TextureFeed::giveBack`), so room taken where a hand found it let a request asked later fill the pool and the first
  wait for ever on room only those behind it held, and textures stood grey for the session (#77). This is Unreal's streamer starting a stream-in only
  within `r.Streaming.MaxTempMemoryAllowed`, and the preparation's own dispatcher, which admits a chain before a thread
  starts it. Refused: the front request allowed past the pool's most, which keeps a wait that only the consumer's order
  frees; a pool sized for the ring, gigabytes for 64 requests at 8192 texels; completions taken as they finish, which
  gives up the order that stands one image on one frame in two processes; a standing file admitted with no room,
  which left 64 files, 1.4 GiB of 4096-square ones, in flight when the device is shortest of room; a second bound
  beside the pool, two admissions for one question.
- **A preload is a guess, skipped past the budget** (`CellPreloader`), and asked again later, a door's destination
  asked before it is found, which loads its references for good. Refused: waiting for room, which stalls the queue.
- **The navigator's tiles stand under the one budget and yield first** (`NavMeshTilesCache`,
  `Resource::EvictionTurn`), with no cap of their own: every tile stays while there is room, and past the budget a
  tile nothing uses goes before any other cache's entry, since it is a read away in the tile store and a model is its
  file read and built again. Unreal's streamer drops by a retention priority in the same way. Refused: a cap derived
  once at a start, the fixed share this design refuses; tiles and models in one order by use, which kept 842 MiB of
  tiles on a handheld's Repack tour beside 8,901 models loaded again
  (`docs/research/2026-12-03-navigator-tiles-and-the-budget.md`); every entry ordered by its cost over its size, as
  GreedyDual-Size and Squid's `heap GDSF`, which wants a cost nobody measured for a model and every cache ordered
  by it.
- **A kept tile is filed under the tile store's key**, one digest naming it in memory and on disk. Refused: upstream's
  key, a copy of the recast mesh compared whole, which was 55 to 61% of what a tile kept
  (`docs/research/2026-12-03-navigator-tiles-and-the-budget.md`).

## The interface

MyGUI draws the whole interface, as upstream; only its backend changes. `MyGUIPlatform::GuiRenderManager` is the seam,
implemented by upstream's OSG manager and by `MyGUIRtx::RenderManager` over `Rtx::GuiRenderer`: an extent, a table of
textures and one call that draws triangles. A picture inside the interface is traced from a scene of its own, with no
history; pictures the game writes in memory reach the renderer through `shareTexture`, which sends what changed. The
settings pages and the launcher take their menu orders from the core.

- **The interface is drawn in the present's submit, and in one of its own where the present takes no image**
  (`GuiDrawer::present`): one submit a frame where the window shows, and never a frame that defers the interface's
  vertices for a submit nothing makes, as a minimised window's did at a menu, a staging block a frame until the
  device refused one (GitHub issue 94). Refused: the swapchain image taken before the interface is prepared, which
  splits the present in two for every frame to spare an unshown one a submit; no interface on an unshown frame,
  which leaves a screenshot and a frozen frame without it.

### A live scale and font size

`[GUI] scaling factor` and `[GUI] font size` apply while the game runs (`research/2026-10-31-mygui-font-lifetimes.md`,
`research/2026-10-31-mygui-list-line-height.md`).

- **Derived, not cached**: the fit is computed at every layout and compared with the last. Refused: one raster for the
  largest scale, always paid; a restart.
- **One owner, one call** (`Gui::InterfaceFonts::fit`) rasterizes the fonts and refits the texts, lists and pages, in
  order. **A font is rebuilt in place**, its handle kept. Refused: loading the fonts again by name, which leaves every
  text holding a deleted font.
- **Every font user is known by construction**: texts and lists stand in MyGUI's factories and enter a registry.
  Refused: a walk of the widget tree, which misses skin children and popups.
- **The font size has one reader**, `WindowManager::getFontSize`, which a test holds file by file.
- **A window that keeps sized rows lays them out again** (`WindowBase::refitText`), and a book is typeset again.
  Refused: rebuilding the whole interface, which loses every window's and Lua element's state.
- **The sliders apply when they settle**, not under a drag.

## The core

`components/rtx/`. What is true of Morrowind's content, of light transport and of what the scene is, written once for
every backend. Its folders stand in an order: a folder includes only the folders before it, and a folder inside another
is part of it. `RtxSourceTreeTest` holds the order against this table.

| folder              | holds                                                                   |
|---------------------|-------------------------------------------------------------------------|
| `shaders/`          | the structures core C++ and GLSL both read                               |
| `common/`           | what knows no scene: contracts, results, slots, runs, threads, the clock |
| `image/`            | a texture file read: its formats, texels, alpha, levels and painted light |
| `scene/`            | `SceneDesc`, its rows and tables, and what makes textures of it          |
| `preprocess/`       | `ContentPreprocessor`, its keys, cache and costs; the passes in `shape/` and `texture/` |
| `frame/`            | what a frame is asked for and sampled with: the camera, the reconstruction |
| `world/`            | the sky, the air and the water a frame is told, and the sea's waves      |
| `renderer/`         | `Rtx::Renderer` and what it hands, reports and writes                    |
| `mirror/`           | the walk from the scene graph, how it reads a surface and a lamp; the cell ring in `cells/` |
| `prepare/`          | the loading screen's walk of every model the content names into the store |
| `environment/`      | the sky read out of the content files                                    |
| `view/`             | the pictures traced away from the eye                                    |
| `tables/`           | what makes the tables the build computes once and compiles in: the blue noise, the fog's noise, the specular albedo |

- **`Rtx::Renderer` is one traced image, whichever API makes it**; each call is worth a whole scene or frame, never an
  instance or a pixel. Each consumer takes the part it calls: `SceneHolder`, `PictureRenderer`, `GuiRenderer`.
- **A null backend** (`OPENMW_RTX_BACKEND=null`) keeps every promise and draws nothing, so CI runs upstream's
  integration tests through the ray tracer's whole game side, as Unreal's `-nullrhi` does; chosen by the environment,
  never a setting. Refused: a third `MWRender::Renderer`, which tests none of it; lavapipe, which lacks an extension the
  backend requires.
- **`Rtx::SceneDesc` is everything a backend needs of a world**: meshes, materials, textures, placements, deformers and
  the per-frame lists. It appends and deduplicates, and a slot is never renumbered, so a hit reads it as its index.
- **What the trace draws by is a placement's key, never its slot** (`MeshInstance::mKey`): the walk's identity of it
  or the ring's reference and part, hashed, which seeds a soft edge's dither and a see-through draw and settles
  coincident sheets, as Cycles keys an object's random number by a hash of its name and not its index. The ring's
  placements take their slots in the order the reader's cells are adopted, which its thread's timing decides, and two
  runs that laid one scene out two ways drew two pictures. Refused: the transform, which moves with an actor and
  flips a tie on every frame it walks; adopting the reader's cells in the order asked, which holds the ring to its
  slowest read. **Its upper half rides in the class word** (`INSTANCE_KEY_BITS`), which every candidate's test reads
  already. Refused: a word of its own, which held one more register in RADV's `media` and took it past its ceiling.
- **A vertex's normal and colour are packed for the device once**, by the user's decisions: an octahedral normal with a
  "present" bit, the colour in half floats, none clamped. Refused: `SNORM` normals with no "none", `UNORM` colours that
  clamp, sRGB bytes.
- **`Rtx::SceneExtractor` mirrors an OSG subtree** into a `SceneDesc`, its identity maps living across walks, so a still
  frame costs what moved; what a walk did not meet is swept after it.
- **The tables a world fills and empties cell by cell are steady maps** (`Rtx::SteadyMap`): linear probing with
  backward-shift deletion, so a table's load is its size over its slots however long the session churns, and one
  reserved for the most it holds at once never moves its entries on a frame. `rooms-held` names the table that grew
  (`Rtx::PastRoom`). Refused: Boost's open-addressing maps, whose anti-drift lowers the maximum load on an erase from an
  overflowed group and rehashed the Repack's frozen roots short of their room, then again and again once the rehash
  had shrunk them back to their size, a reservation of twice the room only postponing it; a node or chained map, an
  allocation an insert; a dependency for it, by the user's decision.
- **The cell ring** (`mirror/cells/`) stands the world past the loaded cells, which rays reach: the ground, the statics
  as instances of their templates, the lamps. A reader thread prepares cells and the frame adopts them a little at a
  time. A reference a local script enables or disables stands behind a gate the game evaluates
  (`MWScript::VisibilityGates`). The size rule thins what reflects light, never what gives it. Refused, by the user's
  decision: a cache of what no cell holds, which the resource cache and the ring's hysteresis already cover.
- **A billboard the ring stands turns to the walk's eye on every walk** (`Rtx::facingEye`, one turn for both walks):
  the reader keeps a part's billboards apart from what is above and below them (`PartTurns`), and the placer moves the
  few placements under one, so a replacer's glow card faces where it will face once its cell loads. Refused: the
  rotation the file was authored with, which stood a card facing wherever its file left it until its cell loaded and
  snapped it round when it did; the template's own node turned, which every clone and thread shares.
- **One table between the frame and the cell reader, a record a cell** (`Rtx::CellTable`): each of a cell's two reads,
  its own and its groundcover's, is a stage — wanted, in hand, read, adopted — that the frame and the reader move it
  through under one monitor, so "is it on its way" and "is the band whole" are a record's answer. Refused: a request
  list re-sent whole as the eye moved, the lists handed over and the takes counted between them, kept in step by hand.
  The reader's thread and the monitor are `CellSupply`'s, over the table, and `CellStreamer` holds the frame's policy.
  Refused: one class of the thread, the lock and the policy.
- **The placer holds the cells and decides what of them stands, and three things beside it stand apart**: what the
  game says of a reference (`ReferenceWord`, the word kept for the cells not yet held and the one rule of what it
  keeps down), a ground's rows (`GroundAdopter`) and the asks by distance (`RingAsks`). Each is stood up with no
  reader's thread, the placer among them over a cell made by hand. Refused: one class of all four, which only a
  ring with its thread could test.
- **A reference the game moves to no finite place is held away and refused once**, named by its number, as both
  readers refuse a content's place; a lamp whose anchor passes a float through the place is refused where its light
  is made. Refused: the assert, on a place a script or a save supplies.
- **Refused in the ring, each measured or looked at first** (`research/2026-12-01-ring-retarget.md`): a held row's
  trim, since the rows held 59.3 MB for 31.4 MB of content at a reach of ten and 103.8 for 69.3 at thirty, within
  the half the reader's models are trimmed to, and a trim allocates on the frame that adopts; cells let go a few a
  frame, the rows' moves 0.47% of a crossing; a model's packed streams given back once adopted, a second lend
  protocol and a race between a model let go and a cell read naming it, for 64 MiB on the handheld's largest list;
  rooms sized from the reach, `rooms-held` reporting no table past its room at thirty; and holds in place of
  OpenSceneGraph's count in `ChainKeys`, whose retire is 0.06% of the crossing and whose count no site can forget.
- **The reader lends cells and models, and nothing else**: a ground layer holds its image for as long as its cell is
  lent, the texture table's row holds it from the adoption on, and the image manager's cache answers one object a
  file while either does. Refused: a reading of each ground texture lent a cell and given back by the frame, a
  fourth stream of returns for a hold the cache already keeps. What a reader keeps between cells is its own, the
  groundcover's collector as the storage's (`GroundcoverSource::makeCollector`), so a source the frame owns holds
  nothing of a read.
- **The ring adopts one cell a frame, and a flight faster than that keeps up with leaves the far rim behind**: a band
  of reach `r` cells gains `2 (r + 1)` cells a cell flown, so one a frame keeps up to `8192 f / (2 (r + 1))` units a
  second at `f` frames a second, 22,300 at the default reach of ten and sixty frames and 7,930 at thirty
  (`research/2026-12-01-ring-adoption-at-speed.md`). What the rule itself leaves lacking is counted
  (`AdoptionBacklog`), and `ground-stands` holds the ground short by no more than that, and the cells the game
  stands, which are adopted first, to every one at any speed: a stop that stands or flies within the bound is held
  to every cell. Refused: a second cell on a frame the band is behind, the batch behind a threshold, whose frames
  grow with the speed flown.
- **What the frame gives back is appended into room the reader made when it lent it** (`CellSupply::publish`,
  `CellReturns::makeRoom`): a read is filed with room for every cell and hold then lent to come back at once, as
  `Spares` keeps room for every object to be spare, so a publish copies pointers and reaches the heap for none,
  whatever the reader's lag; a walk's collect of what was filed makes room for every record's read first
  (`CellTable::collectFiled`), by the same rule. Refused: a list grown where it is appended, which grew under the lock whenever the reader
  lagged a second publish; and a swap into a hand the reader emptied, where what waited for the hand grew the frame's
  own list by the same lag, so a walk's allocations followed the clock.
- **The reader runs at most `CellTable::sReadAheadMost` reads ahead of the frame**, a read nearer than every one waiting
  taken past it, so a settled walk's wait for its nearest cell is never a wait for room. Refused: a reader let read a whole band ahead of a frame that adopts one cell a frame.
- **The world is whole before a frame shows it** (`Renderer::standWhole`), asked at the three places upstream's
  `Scene` changes the cells, at a door, a load and a crossing alike: what the game stands for itself, a tier of its own
  (`HoldTier::Near`: the walk's placements and its active grid's ground), the rest of the drawn reach streaming in
  behind the first frames, nearest cell first, in the game and every harness command but the tour, which holds the
  whole reach (`RunSetup::mStandsAtChange`, `VerbPolicy::mStandsAtChange`). A harness stop that measures or pictures
  waits for the whole world before its first measured frame with its clock held, which is when a frame is taken and
  not how the world loads; a played window's stands from its first frame. Refused: holding the whole reach in the
  game, a loading screen that grows with it, some 2800 cells at thirty; and holding nothing, which drew the player's
  own cell in stand-ins. The ray tracer loops covered frames from the change's position — the walk, the hand-over,
  no trace — until no cell of what it waits for is left to stand and no resident of its tiers stands nothing, under the
  loading screen only where the first frame is not whole, so a crossing whose reach stands shows no screen; the band
  past the reach streams on behind it, hidden. Refused: waiting out the band, which held every crossing of a flight
  for the rim it reads ahead. A wait that brings
  it no nearer for ten seconds shows the world, said. Refused: the preload worker blocking until the ring stands,
  which waits on the main thread with nothing between them; a timed hold.
- **What the game preloads is asked ahead** (`MaterialsAhead`), by the user's decision: the game's cell preloader
  tells the renderer each model it loaded, on its worker (`Renderer::notePreloaded`), about a second before it
  predicts the crossing, and the renderer reads the model's materials there, with none of its meshes, and holds their
  textures `Hidden` at their floor until the walk that places the cell's objects asks the rest. A change of cells
  waits for what stands nothing, so a texture at its floor does not hold it, and a cell's objects arrive a cell away
  or more. The models held are the 1024 told last, since nothing tells when a preload ended. Refused: the textures
  known first as the game inserts a cell's objects, under which a crossing into a cell of 170 such files held the
  handheld's frame 90 to 220 ms; the same asked at the finest footprint, as the walk asks, which under the
  handheld's cap stood shown content late, a mesh standing nothing on 177 measured frames of a leg against 32; the
  cell reader resolving each cell's objects itself, which writes the game's rule for what an actor wears a second
  time; and the model list handed over on the main thread, which loads each model twice
  (`research/2026-12-02-crossing-holds-for-what-the-game-inserts.md`).
- **A flipbook's every frame stands with its material** (`MaterialTable::setFrames`, `MaterialResolver::takeAhead`):
  the mirror reads the whole list of a `NifOsg::FlipController` and of an enchanted glow's `SceneUtil::GlowUpdater`
  where it finds a node's controllers (`FlipbookFinder`), and the scene's material holds each frame at its own tier
  and asks it as the map it turns is asked, so a change of cells waits for them all and a turn shows a texture that
  stands. The map a flipbook turns is the one its own state set states at the unit it writes (`flippedMaps`), which a
  model at rest answers as one under its clock does: what the game preloads and what the ring stands hold the frames
  before a walk meets the model, and the loading screen's preparation makes each frame's chain and files each frame
  among its model's files (`research/2026-12-04-flipbook-frames-and-the-preparation.md`). A flipbook is resident as
  one thing wherever one is shipped as one texture, Unity's a grid of sub-images
  ([Unity](https://docs.unity.com/en-us/engine/current/manual/visual-effects/particle-systems/particle-system-modules/part-sys-tex-sheet-anim-module));
  a `NiFlipController`'s is a file a frame. It costs a slot and a file a frame for as long as the material stands, 37
  and 12.3 MiB for the flipbook reported, and a material holds 256 at the most (`MaterialTable::sFramesMost`). A frame
  that stands nothing is counted as shown from the first, since its turn is a second away.
  Refused: each frame met as the flipbook turns to it, which drew the stand-in's grey over an additive surface on 38
  of a replacer's first 180 frames, drew no glow on 31 of an enchanted blade's first 120, and asked nothing for a frame
  the flipbook left before it stood; the frame that stood last shown until the next has, which stutters the first lap
  and keeps the second fault; a stand-in that adds nothing to a blend, which shows no lightning for those frames; the
  map found as the one showing a frame of the list, which a model at rest need not show
  (`research/2026-12-04-flipbook-frames-arrive-as-shown.md`,
  `research/2026-12-04-glow-sheets-and-flipbooks-at-rest.md`).
- **What is counted as missing or coarse is what is shown** (`isShown`, `ResidencyReport::mMissingShown`,
  `mBelowWant`): the residents of `HoldTier::Shown` and above that stand nothing, and the textures of those tiers
  planned below their want. What is held hidden, a predicted band's ground and what is asked ahead of a cell, is in
  nobody's sight, and the plan lowers it first. Refused: every demanded tier counted, under which a tour's crossing
  waited for what no frame shows, a frame that drew every texture in view was told as one that drew stand-ins, 485
  of them at the most on a leg that drew 45, and every texture counted below its want under a cap of 3600 MiB was
  one no frame drew (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **Ahead by upstream's predictions, hidden until in reach**: a view the preloader holds is a slot of
  `Rtx::PredictedBands`, which `TracedTerrain::preload` fills with the position predicted and returns; the streamer
  wants a band of cells around each centre after the eye's, holds their ground `Hidden` and asks their materials from
  the nearest centre, so the land arrives whole. The view's reset or going is upstream's own word that the position
  is predicted no more. **A target keeps the two centres nearest the eye** (`CellTarget::sCentresMost`), by the
  user's decision: each is a whole band read and held, and nothing else bounds the views the game preloads into.
  Refused: blocking the preload worker until the band stands; every centre a band.
- **The bands follow the eye once it moved an eighth of a cell over the ground** (`CellStreamer::sFollowShare`): a
  retarget relaxes and sorts the table's whole band under the monitor the reader files through, and on every frame
  of a moving eye it was half the ring's walk at a reach of thirty cells
  (`research/2026-12-01-ring-retarget.md`). The band reads a cell ahead of the reach, of which seven eighths are
  left, and a ground's tier is asked an eighth past the reach. Refused: the eye's exact position, its height
  among it, which a head's bob moved.
- **A cell's ground is held `Shown` inside the drawn reach, `Hidden` in a band past it, the eye's or a predicted
  one, and `Kept` past every band, and indoors the land rests**:
  the grounds held `Kept` and the reader's wants withdrawn, so the plan keeps the exterior while it fits beside a
  room and gives its room to the room where it does not. Refused: the ring's whole hold live beside a room nothing of
  it is drawn in.
- **`Rtx::ContentPreprocessor` is the one way anything is computed from the content**, one on each thread that reads
  content. Every pass states everything it reads, which is the key its output is filed under in the content store.
- **`Rtx::SceneUploader` hands a scene to the backend once a frame**, in the cheapest of three ways: place what moved,
  extend with what arrived, or rebuild.
- **A mesh's runs stand where they were placed** (`RunAllocator`, best fit, touching holes merged): a handheld Repack
  flight of 32 legs left 2357 vertex holes and 1513 index holes among 3.1 M vertices, whose free elements an earlier
  leg measured at 0.03 M and 0.13 M, a run the next mesh of its size takes again. Refused: compacting, which moves live
  geometry and every device address built from it for room that small.
- **The world a frame is told** (`world/`): a `WorldReading` becomes the frame's sun, moons, sky, clouds, fog and water;
  the sky's sheets and meshes are read out of the content once.
- **A weather's air is measured over its record's share of the reach** (`distantFogRamp`), by the user's decision:
  the ramp ends at the record's distant fog factor of the reach, never nearer than the original's 7168 units, and
  its depth is the record's and the record's offset summed, as MGE XE scales a distant fog and every OpenMW weather
  record states the pair (GitHub #89). Refused: the record's depth over the reach whole, the rule before, under
  which an ash storm over ten cells let through 0.63 of what stood three cells off; the ring of cells drawn in with
  the weather, which streams some four hundred cells at every change of it and which MGE XE does not do; a storm
  measured over the original's view whatever the reach, a step in the air where a depth crosses one
  (`research/2026-12-02-a-storms-air.md`).
- **The weather's air runs as far as the world is built** (`fogAlong`, `fogFarthest`), by the user's decision: the
  volume's to its reach and the layer's closed form past it, even, for a ray that finds nothing as for one that meets a
  hill, and a mirror's leg by the same ranges from the eye. Refused: the air ended at the volume, sized when the reach
  was four cells, under which clear weather over ten let through 0.68 of everything past 3.7 cells; the band read once
  for the stretch, which drew plumes across the sky.
- **A lamp with no body is not seen in the air** (`Shaders::lightSeenInAir`, `LIGHT_BODILESS`), by the user's
  decision: a light whose model holds nothing drawn, by the mark upstream leaves on it (`SceneUtil::isEmptyOfBody`),
  lights surfaces and what stands in the air, and the fog turns none of it toward the eye. The content stands one
  where it wants a wall lit with nothing to show for it, the glint off a cave's pool for one, and a point's light in
  fog draws the point: a ball of light hanging over the water (GitHub #92). As a fill light is taken out of Unreal's
  volumetric fog by its volumetric scattering intensity. Refused: such a lamp out of the air's field whole, which
  took its light off a cave's crystal and off smoke with the ball; every lamp out of the air, which leaves a town's
  fog unlit at night and a tomb's mist unseen; an even phase for such a lamp, which left a haze where the ball
  stood; a source as wide as what the light stands in for, which no record states
  (`research/2026-12-04-lamps-with-no-body-in-the-air.md`).

### Materials

- **A blend is a pane where a cut misstates much of its texture**, by the user's decision: a blend's texture is a mask,
  cut at a half, where that cut misstates less than `sPaneCutMisstates` of its painted cover, and a pane drawn at its
  alpha where it misstates more or the texture never reaches solid (`DiffuseAlpha`), measured once on its finest level
  with its facts. As the OpenGL renderer draws every blend at its alpha, a pane draws it at no noise. Refused: a
  texture reaching solid anywhere as a mask, which cut GitHub #80's crystal; the eye meeting every texel of a mask by
  its alpha, as RTX Remix's primary rays meet a blended texel, whose noise over a crystal the user refused; a list of
  textures, as Remix tags them. What it costs: no profile but vanilla shows a gap at the threshold, so a few decals and
  chalk drawings fall to either side by little, and a pane that lies on nothing takes no bounce
  (`research/2026-11-30-blend-mask-statistics.md`).
- **A layer that lies on the solid behind it is that solid's paint** (`liesOn`), by the user's decision: within
  `DECAL_GAP_MOST` of it along its normal and its plane within `DECAL_PLANES_AGREE` of the solid's, its albedos laid
  over the solid's by its opacity and lit with the solid's light, bounce included, and the solid's rays leaving from
  past it, as RTX Remix blends a decal's material down onto the surface it sits on and Unreal's and Unity's DBuffer
  decals are laid into the material before the light; the rasterizer lights a decal with its wall's light. No mesh
  marks itself a decal, so the rule is the geometry's, from the gaps measured. Refused: every layer lit by a bounce of
  its own, at a bounce's rays a layer and its noise under the pane filter; a cache of the bounce in the froxels, as
  Lumen lights translucency from a volume, coarser than the wall's own light under a decal and a feature of its own.
  What it costs: a decal's own glow and lobe, contact shadows within the paint's step, a stage of its own over the
  tiles a decal lies in, and sixteen bytes a pixel (`research/2026-11-30-blend-mask-statistics.md`).
- **The surface is glTF 2.0's metal-roughness** (`shaders/brdf.h`); a vanilla surface is that model with no specular
  reflectance.
- **A mapped normal's light fades by GGX's shadowing**, as Cycles fades it (Conty Estevez et al. 2019). Refused: Chiang
  et al. 2019, flat patches at a grazing sun; no term (`research/2026-11-07-bump-terminator.md`).
- **The normals the content smoothed across a hard edge are split, each face taken as it is wound**
  (`CreaseSplit`), as Assimp's `GenVertexNormals` and Blender take a face: the winding is what the rasterizer culls by.
  Refused: a face turned to the side its authored normal stood on, which took a thin fin's two faces for one plane and
  lit Vivec's entrances from behind their walls (GitHub #83).
- **A shadow ray leaves from the surface the vertex normals describe only toward the facet's terminator**, the lift
  fading to nought where the facet meets the light at a cosine of a half, as Cycles weighs Hanika's offset, at a cutoff
  Morrowind's coarse rocks need. Refused: the lift on every ray, which took the sun past a ledge to the wall under it;
  Cycles' tenth, which cut hard wedges into the rocks (`research/2026-11-19-shadow-lift-leak.md`).
- **A `_spec` map's blue is an occlusion on indirect light alone**, the diffuse half's by Jimenez's multi-bounce and the
  lobe's by Lagarde's specular occlusion through it, as Filament and Unity's HDRP read a material's occlusion; glTF
  leaves direct light whole. Refused: in the albedo, which darkens the sun
  (`research/2026-11-07-specular-map-blue-channel.md`); a dielectric's F0 scaled by its albedo's brightness, which
  cannot tell a painted shadow from a dark glossy surface (`research/2026-11-28-specular-occlusion.md`).
- **An `_nh` map's relief is marched, as RTX Remix marches it** (Tatarchuk 2006), at OpenMW's parallax depth, once by
  the trace and read back by every later stage, and is a plain shift where it crosses under a texel, so a far surface
  keeps its cost. Only the tuples with maps march, and no setting turns it off. Refused: a max-mip quadtree; true
  displacement (`research/2026-11-08-height-map-range.md`, `research/2026-11-08-parallax-occlusion-techniques.md`,
  `research/2026-11-08-relief-cost-and-noise.md`).
- **A relief is marched in the frame of the sheet its texture is laid on** (`ReliefFrame`): across and down by the
  sheet's own gradients, up along the shading normal by a height over the plane, so every ray meets one solid and the
  motion measured to the texel a march shows fetches that texel's history. Refused: the mesh's tangents, unit and
  square, the rasterizer's, whose relief moved under a step aside and swam under a temporal upscaler; the relief in
  FSR's reactive or composition mask, which traded the smear for shimmer (`research/2026-11-21-relief-frame-swim.md`).
- **A mod's detail, decal, bump and gloss maps are read as `objects.frag` reads them**, behind a material's bit and
  from a row of their own (`MATERIAL_MOD_MAPS`), so no other hit's read moves; compiled into every kernel, which holds
  no more registers on either AMD driver for it (`research/2026-11-19-one-kernel-registers.md`). Refused: under the
  normal maps' constant, which runs their kernels for one detail-mapped bottle; in the material's row, which moved every
  kernel; left unread; a constant of their own, a tuple doubled for nothing
  (`research/2026-11-15-mod-maps-registers.md`).

### Content the renderer cannot use

Never an assert and never the end of a frame: readers answer with a `Result`, every refusal is reported once to
`Rtx::Refusals`, a refused texture draws as a stand-in, and anything else refused is left out.

- **State is read by what it does, not by its presence** (`statereading.cpp`): only a stencil test that can reject is
  unread.
- **An image file is read where upstream's reader reads it, and nowhere else**, by the user's decision: a DX10 DDS of
  BC1, BC2, BC3, `BC7_TYPELESS` or eight-bit RGBA or BGRA (DXGI 27-29, 70-78, 87-88, 90-93, 97), which OpenSceneGraph's
  reader has no case for, draws the warning texture in both renderers. A replacer made for OpenMW ships none: of the
  46 k loose DDS files under the PBR stack and the Repack, none has a DX10 header. Refused: a reader of the fork's own
  for them, content upstream cannot show.
- **Faces a wireframe draws are lines, left out as an `NiLines` is**, by the user's decision: a ray meets no width of a
  line. Refused: thin ribbons; faces, a filled sheet where OpenGL draws lines.

### Reconstruction

- **`RenderProfile` is what a run decides once, and `Reconstruction::resolve` the one rule** for who filters the light,
  the jitter, the noise source and the texture level bias (`frame/reconstruction.hpp`).
- **Who filters the light follows what the upscaler takes**, a capability and never a vendor: the renderer's filter with
  no upscaler and under FSR, the upscaler under DLSS Ray Reconstruction. A frame asked unfiltered under an upscaler that
  filters is refused before its first frame.
- **What a filtering upscaler is handed is what measured cleaner under it**, from NVIDIA's guide's rules, each measured
  (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`).

### The content store

What the preprocessor makes of the content is kept across sessions in `ContentStore::Store` (`components/contentstore`),
filled on the loading screen (`research/2026-11-08-normal-map-chains.md`).

- **The store is the game's input**: every form the renderer reads of a file and every derivation of one is made on the
  loading screen and read in play; the game computes only a miss, through the same pass, and counts it. Refused:
  refusing content the preparation did not see, which a script's spawn breaks; a cheaper second path for a miss.
- **The device's derivations stay at arrival** (the normal spread, the sprite light bake, the ground composite), and no
  acceleration structure is stored, as a driver update invalidates it.
- **The key is the content** (`ContentStore::Key`): the pass's name and version and every byte it reads. Refused: path,
  size and time, which a file inside a BSA makes quietly wrong.
- **One file an entry, and every entry untrusted**, as ccache and Bazel's disk cache keep theirs: a trailer states what
  the entry is with its digest, a file that does not match is a miss and deleted, and a write is a rename out of the
  one folder its temporaries stand in, which a start lists, and beside it only the formats' folders the store's own
  stands among. Whether an entry stands is one `stat`
  (`Store::holds`), and the read that reaches a faulted one finds it. Writes are filed in the order they came, a
  payload past the queue's bound in its turn. Refused: SQLite, by the user's decision; a pack file a pass; a sync
  before each rename, where the digest finds what a power loss left; a trailer read for every entry a preparation's
  manifest names, thousands of files opened at every start.
- **An entry's file stands in its kind's folder, and holds a digest a segment** (format 3): the start loads one kind's
  small entries and passes a kind held at any size by without opening a file, and a made chain is filed a segment a
  level, its form's byte last, so a range of its levels can be read and checked alone, as KTX 2 indexes its levels.
  Refused: the kind read off each file's trailer at the start; one digest over the payload, which a ranged read
  cannot check.
- **An entry's file stands in its version's folder under its kind's, and what no build kept makes is a folder retired by
  a rename** (format 4, `Store::start`), by the user's decision: a version none of the last two builds to start makes,
  and every older format beside the store's own, are found by listing a few names, moved into the temporaries in one
  step whatever they hold, and deleted there by the store's thread a bounded turn at a time whenever nothing waits to be
  written (`Store::sRetiredMostATurn`), a turn no `flush` counts, so neither a write, the loading screen nor the exit
  waits for a deletion, and one a kill stopped is taken up by the next start. Chromium's disk cache moves a stale cache
  aside under an `old_` name and deletes it from a background task
  ([`DelayedCacheCleanup`](https://chromium.googlesource.com/chromium/src/+/master/net/disk_cache/cache_util.cc)).
  Refused: the sweep that read every entry's trailer once the builds kept changed, first in the store's queue, 463 s
  over a player's 200,000 entries with every write, the loading screen and the exit waiting behind it, begun again by
  every start that ended first, and 5.1 s over the desk's 152,723 where the kinds' folders list in 0.2 ms (GitHub issue
  95, `research/2026-12-04-content-store-sweep.md`); that sweep a shard a turn with its place kept in the marker, as
  ccache cleans one subdirectory at a time ([ccache](https://lists.samba.org/archive/ccache/2021q2/001640.html)), which
  still opens every entry at every change of a version; an older format's folder left beside the new one, as format 2's
  was, 31 GB on that store; its entries moved over, a second number beside the format's and a path to delete in a later
  release.
- **One file of a name waits beside the entries** (`Store::writeBeside`): a later one takes the place of one still
  in the queue, so a store whose thread is held queues a file a name and not one an interval.
- **One store, in a component of its own**, which any owner may hold one of, with its kinds and their versions stated
  by the owner (`ContentStore::Policy`).
- **The navigator's tiles in the content store** (`DetourNavigator::NavMeshTileStore`), by the user's decision, shared
  by every profile: a tile is keyed by everything Recast builds it from by value, so whatever moves a triangle keys a
  new tile, and a version a test holds stands for the code. Refused: SQLite; a key of model paths and transforms, which
  read one pose back for every pose (`research/2026-11-10-navmesh-cache.md`).
- **The frame asks the store nothing, and the store holds nothing in memory**: what a frame needs of the content rides
  what it reads, a fold on its geometry and the facts on its header, so every ask is a loader's and reaches the disk.
  Refused: the store's memory for the frame, which held every shape at any size and the newest small entries, 222 MiB
  of shapes and 87 MiB of the rest on the Fullrest Repack, loaded at every start; a file read on the frame's thread.
- **No size cap**, by the user's decision: an evicted entry is one play computes.
- **Every normal and data map's chain is rebuilt, and a colour file keeps its own**, by the user's decision: data maps'
  shipped chains are often wrong below level 0, colour chains rarely.
- **The filter is a box of the level above, a normal averaged as a vector**, in linear light for a colour, weighed by
  alpha only where alpha is coverage, as Unreal's `SimpleAverage`; the spread measured from the finest level (Toksvig).
- **A normal map is whole in BC7, in one encoding**, by the user's decision: the normal in three channels and its height
  in alpha (`research/2026-11-09-content-preparation-cost.md`). Refused: BC3, a normal at 5:6:5.
- **A coarser level is encoded on the host in the file's format**, through rgbcx, approved by the user. Refused: an
  encoder of our own; encoding on the device.
- **Every chain the store keeps is whole**, by the user's decision: a block file's built levels are kept under its
  finest as the file holds it, so a slot reads every level it stands at from the store and none from the file. Some
  700 MiB more over the desk's three profiles, a twentieth of the store. Refused: the coarser levels alone, under
  which every arrival read its file for the finest.
- **A loose chain is whole in BC7**, by the user's decision.
- **A BC7 file is read as it is, both BPTC spellings one format in the encoding its slot reads**, as BC1 to BC3's
  spellings are: a colour a tool wrote as `BC7_UNORM` read as data would stand brighter than painted. Its blocks are
  decoded whole through the readers that know every format, by bc7decomp (`research/2026-11-30-bc7-decode-cost.md`).
  Refused: the file's `_SRGB` flag deciding; the finest decoded once into a loose buffer, a second route beside the
  readers. BC6H stays refused, by the user's decision: no slot gives an HDR float file a meaning.
- **A BC7 file's chain keeps its finest as the file holds it**, wherever a block file's chain is built, its coarser
  levels encoded in BC7; a BC7 normal map alone is made whole, laid again as unit normals. Refused: the finest encoded
  again, a second generation of BC7's loss.
- **rgbcx and bc7enc are made faster where they stand, and make the same blocks**, by the user's decision
  (`research/2026-11-13-preparation-cpu-by-codec.md`). Refused: a painted block made with its file's own selectors,
  faster for worse blocks and every store made again.
- **A vanilla colour reaches the trace as it was painted**, by the user's decision: the OpenGL renderer and RTX Remix
  draw it so. Refused: dividing out an estimate of the light painted in, its brightness blurred on a coarse grid, which
  took out the grime Morrowind paints the same way, Balmora's walls clean.
- **A model's vertex colour tints by its hue and a share of its brightness** (`VERTEX_COLOUR_SHARE`), by the user's
  decision, as RTX Remix's `rtx.vertexColorStrength`: the colours hold both baked shadow, which the trace casts again,
  and grime, which nothing else draws. Refused: the hue alone, which drops the grime; the colour whole, which darkens a
  corner twice.
- **One specular layout, a classic map converted**, by the user's decisions: a `_spec` map whose channels spread little
  is classic, and it and its diffuse are converted per texel as Khronos converts specular-glossiness. Refused: the
  layout as a setting; every map read as metal-roughness.
- **A file is read and its chain built on a worker**, never on the frame or the reader: a slot stands in until both
  land, so the device is handed the file once. Refused: the file drawn as it stands meanwhile, handed over twice.
- **A texture the device stands whole keeps standing while its file is read again**, for a finer want: only a slot
  with nothing whole draws the stand-in. Refused: the stand-in for the read's length, a grey a bake could keep.
- **A ground composite is made only of layers the device stands whole**: a chunk waits on its stack until each has
  arrived, and the device says, in the log a tour reads, any layer that draws the stand-in as a bake is recorded.
  A layer whose file failed counts as standing, what stands for it being all it will ever read, and a frame looks at
  sixty-four waiting chunks at the most. Refused: rebaking a chunk once a late layer lands, a second bake for what
  waiting never makes wrong; an ask with a failed layer dropped, which leaves its chunk summing its stack at every
  hit for good.
- **The store is filled on the loading screen, in the game's own process** (`Rtx::ContentPreparation`), by the user's
  decision: every model, land texture and run-time texture the content names, read as play reads them. Refused: a
  child tool behind a pipe protocol; a launcher tab, a second route.
- **The preparation's memory is dispatched**, by the user's decisions: the largest queued chain that fits a budget of
  the available memory goes to the thread whose scratch it grows least, as Ray schedules by stated memory, a chain's
  peak predicted from its header; a head that does not fit is reserved and smaller ones backfill (EASY, Lifka 1995).
  Refused: a semaphore, which blocks on its head; the resident size, which lags.
- **The preparation is incremental by each file's stamp; the lookup is by content**: a manifest trusts a stat, as
  ccache's direct mode does, and every lookup is keyed by the bytes, so a lying stamp costs a miss, never a wrong
  answer. A model stands only where the store holds every entry its walk made, as the Remote Execution API's action
  cache does.
- **A quit asked under the preparation leaves the wait and stops it**, and the engine's start runs on to its loop,
  which ends before a frame. Refused: ending `Engine::go` early, a change to upstream's start its own data loading
  does not make either.
- **A pass's version is held by a test** (`RtxPassVersionsTest`), which digests its outputs over fixed inputs, so a
  forgotten bump fails. Refused: the build's revision in every key, which empties the store at every build.
- **The scene graph stays the renderer's one input**: the store holds what the mirror derives, not models.

## The backend

`components/rtxvulkan/`. `VulkanRenderer` is `Rtx::Renderer` over Vulkan; its members are declared in construction
order. The folders keep the core's rule, in this order, with `VulkanRenderer` and the owners beside it over all of them.

| folder      | holds                                                                                                 |
|-------------|-------------------------------------------------------------------------------------------------------|
| `shaders/`  | the GLSL, by the folder of the pass that dispatches it; `lib/` shared, `shared/` the backend's headers |
| `spirv/`    | the pinning and the kernel digest, a library the build runs                                           |
| `device/`   | the instance, the device, the timeline, the graveyard; `memory/` for buffers and images               |
| `pipeline/` | compute, graphics and ray tracing pipelines, and how a dispatch is sized                              |
| `frame/`    | the G-buffer a frame is traced into, its steps, and the digests and kept texels a test reads          |
| `texture/`  | the bindless array and the passes a texture is made with as it arrives                                |
| `scene/`    | `DeviceScene`: its tables, structures, skinning and sprites                                           |
| `denoise/`  | the denoiser: the accumulator, the wavelet, the shadow's filter and the composite                     |
| `trace/`    | `TraceChain` and its passes, the sea and the fog                                                      |
| `upscale/`  | `Upscaler`: FSR 3.1.4, ported, or NVIDIA DLSS Ray Reconstruction through NGX                          |
| `present/`  | the swapchain and the present                                                                         |
| `display/`  | `DisplayChain` and its passes                                                                         |
| `gui/`      | the interface's pass and textures                                                                     |

### Device and memory

- **The device holds the queue, the command pool, the `Timeline` and the `Graveyard`.** The timeline is the one clock,
  never read by the host on the frame path; the graveyard keeps what a submit may still read until the timeline passes
  it. A missing required feature refuses the device; an optional extension is taken whole or not at all.
- **A frame's epoch is what the last wait left**, by the user's decision (2026-12-01), the timeline's own rule: a
  slot is free on a frame the frames drawn decide, never the card's speed. Refused: a poll of the queue as a frame
  opens, under which a slot's reuse moves with the device's speed and `repeat` cannot see it; a wait for the
  hand-over before at each opening, which gives up the frame the host runs ahead of the device. It costs a retiring
  slot one frame at the most.
- **A device is held to the widest workgroup and the most shared memory a kernel declares**
  (`sWorkgroupLanesFloor`, `sSharedMemoryFloor`): the sprites' scan and shade run 1024 lanes and the shade keeps
  28672 bytes, past the 256 and 16384 Vulkan 1.4 guarantees
  ([Required Limits](https://docs.vulkan.org/spec/latest/chapters/limits.html#limits-minmax)), so a device under
  them is refused by name where it failed at the kernel's pipeline. A test reads both off every shipped module.
  Refused: the kernels narrowed to the guarantee, a grid of sixteen cells a side for a chimney's column.
- **A pipeline borrows its layout of the pass that made it** (`PipelineLayout`), and the pipelines of one push
  block and one set share one: a set pushed or bound for one stands for the next, Vulkan's
  [layout compatibility](https://docs.vulkan.org/spec/latest/chapters/descriptorsets.html#descriptorsets-compatibility)
  in its strongest form. A pipeline is stated by a spec (`ComputePipelineSpec`, `TracePipelineSpec`,
  `GraphicsPipelineSpec`). Refused: a layout a pipeline, sixty layouts of one statement for the trace's kernels and
  five for the wavelet's.
- **A channel is laid out once and rests in `GENERAL`, and a frame hands its channels over by one dependency**:
  every pixel a trace writes is written before it is read, so a frame carries nothing of a channel into the next
  but its layout, and a barrier an image stated one order forty times a frame (`GBuffer::begin`, `handOver`). An
  arena's image still discards each frame from where another left its memory.
- **A frame's timestamps are reset from the host as it begins** (`GpuTimer::beginFrame`), behind the wait for the
  slot's last frame, and not by a command a zone.
- **A zone states how often a frame opens it, and the timer holds it to that** (`frameOpensMax`): once, a bounce
  ray's stages a ray, the curve and a placement's zones twice, and the frame's bound is their sum. Refused: a bound
  on the frame's total alone, by whose slack other work was filed under a zone's name and the tests placed the world
  ten times into one frame.
- **A call without a device to lose is spelled so** (`checkVkWithoutDevice`), confined to making the instance and the
  device. Refused: one overload with an optional device, which a caller could leave out.
- **Buffer markers in every build, NVIDIA's checkpoints on request** (`OPENMW_RTX_BREADCRUMBS`). Refused: a checkpoint a
  pass.
- **The loader's entry points, not the device's**: `volkLoadDevice` rebinds the process to one device, which the GPU
  tests' second devices would call through.
- **Setup work is a batch written into the device's staging ring**, which the pool lends, riding the next submit.
  Refused: a pool a frame slot, which would stop a deferred batch from riding any submit.
- **The pipeline cache is a file named for the driver and the shaders**, checked by a header of its own before the
  driver sees it, written whole or not at all. A cache that grows while it is read is kept as the driver's short
  answer, which "can be provided as the `pInitialData`" of a new one
  ([`vkGetPipelineCacheData`](https://docs.vulkan.org/refpages/latest/refpages/source/vkGetPipelineCacheData.html)).
  Refused: a save that answers whether it wrote, for the start to try again, which under a disk that refuses writes
  writes a blob every 8 ms of the loading screen.
- **No sparse residency and no defragmentation.** Sparse binding rounds every small texture up to 64 KiB pages, and
  its bind cost is erratic on NVIDIA and unbatched on AMD under Linux; content stands in slots by size class, and a
  slab moves between classes (memcached's slab automover) where VMA would move live allocations.
- **What a frame cannot go without is essential and never refused**; content stands in the arena residency plans
  under the cap, and nothing it holds is refused by the device but a block. Refused: a destroyer thread, since the
  graveyard's destroys were measured cheap.
- **Host writes are staged on every card**: written into staging and copied ahead of the submit that reads, as VMA's
  advanced uploading and D3D12's upload heaps split it. Refused: writes mapped into video memory, bounded by a window
  NVIDIA's Windows driver budgets at nought (`research/2026-11-10-host-writes-on-three-machines.md`); a shared device
  copy (Unreal's GPUScene), which makes each write wait out the frame before it; a transfer queue.
- **A texture's image and sampler stand apart, paired at each read**: AMD's Windows driver hung on a combined array
  (`research/2026-11-09-separate-samplers.md`).
- **The frame's targets are counted from what makes them**, and the reserve is the running mode's.
- **The arena's cap keeps room for one essential growth**, by the user's decision: a doubling table owes its next size
  and a blocked stream its next block (`OwedGrowth`), and the cap stands below the budget by the largest of them, as
  Unreal's texture streaming pool takes what the rest leaves. Two growths at once take the heap past its budget for a
  hand-over, and content gives the room back. Refused: every owner's growth summed, which held 410 MiB of the
  handheld's heap from every texture; a second copy of memory that is appended and never made again; no reserve,
  under which a growth past what the card holds, on a driver that refuses it, ends the renderer.
- **On a unified device the device and the caches split the system's memory** (`SystemShare`), by the user's
  decision: the device is held to what it holds and what the system leaves beside it, less half a gigabyte, half the
  caches' reserve, so as the two meet the caches stop first; that bound is an exponential average over a minute, both
  ways, so a host's spike costs the device nothing and a lasting growth takes its room back within the minute. What
  the device gave back lately, the average of what it held above what it holds, the caches leave it
  (`Resource::CacheBudget::yieldTo`), so a block it gives back is its own to take again for about as long. With one
  reserve for both and no claim, every block the device gave back the caches took for good: the handheld's Repack
  tour with the texture pool defragmenting held the device to 680 MiB by its end. Such a device is told by its type
  (`VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU`), which every driver states; Windows says of it that it has one pool
  ([residency](https://learn.microsoft.com/en-us/windows/win32/direct3d12/residency)). Refused: the bound read each
  second against the caches', which let a block given back go to the caches the next second; a fixed split, which a
  host that grows in a long session outruns; a heap both device-local and host-visible as the sign, which a discrete
  card with resizable BAR states too; the kernel's pressure stall figures, which report a stall once it has happened.
- **An owner of device objects buries them in one order, its destructor's**: a view before its image, a handle
  before its memory. Its move assignment is the destructor and then the move constructor (`takeOver`), the standard's
  example of an object replaced in its storage ([basic.life](https://eel.is/c++draft/basic.life)), and its scalars
  empty as they move (`Emptying`), so the move constructor is the compiler's. Refused: a defaulted assignment,
  which ends members in the order declared, the reverse; a hand-written list of members, which one added and not
  listed leaves in the husk.
- **A buffer that grows is whole from its constructor and grows by one verb** (`GrowableBuffer::ensure`), under the
  growth it was made with: doubling, a scene's tables, whose next size it owes the ceiling; exact, a storage or a
  read-back; or doubling within a room, a scratch. Refused: a verb a rule, chosen at each call, under which a table
  declared doubling and grown exactly owed a growth it never made; and an `open` after the constructor, an empty
  state every method asserted against in owners that held their device from the start.
- **Blocks and the table of their addresses are two types** (`BlockRun`, `BlockTable`): a run joined with another
  under one table makes none of its own. Refused: every run with its table, six tables a scene that no shader read.
- **Refused in the device's memory, each measured or looked at first**: trailing blocks given back, since a room
  after the island crossing holds 127.1 MiB of geometry for 3.41 M vertices reached and nothing past the runs' end,
  which does not recede while the land rests held; a view scene's texture array at its table's room, one doll's
  16 MiB on Mesa's AMD driver against a device feature asked of every vendor; a growth owed by the heap its memory
  landed on, which leaves unowed only staging's next block and read-backs no owner knows ahead; a
  `Buffer::boundInto`, a second, non-owning state for one caller of fifteen lines; and byte counts by the
  allocator's rounding, which the tests hold to values computed by hand.
- **Device memory is made off the frame where it can be kept**: a buffer that grows with its batch doubles within its
  room (`grownWithin`: the normal spread's means, the builds' scratch and the refits'), and a staging block past the kept size goes back only once idle 600 submits, about
  ten seconds, as jemalloc's dirty pages decay (`StagingRing::shed`). The handheld's PBR tour spent 1.9 s of its
  frames in `vkAllocateMemory` before (`research/2026-11-17-longest-frames.md`). Refused: each made to its batch's
  size and let go past its room, made again at the next crossing.
- **A load's staging is flushed between two whole files once it reaches the kept size**, its texture work recorded
  first, so a flush never hands a staged block back before its copy ran.
- **Images used inside one stretch of the frame share memory** (`ImageArena`), each over its span of the fixed order.
  Refused: a frame graph, whose other gains, scheduling across queues and reordering, a fixed order does not use.
- **`DeviceScene` is everything one scene is traced against**, the world's or a picture's. A table the host rewrites has
  a copy a frame slot; what only arrives is one copy written behind every frame in flight.
- **Content's device memory is one arena of chunks, cut into slabs by size class** (`ContentArena`, `SlotLedger`),
  by the user's decision, as memcached cuts its memory into slabs and moves them between classes: a slot is a range of
  one class's slab, a free slab belongs to no class, and a class with slots to spare drains its emptiest slab for
  another. Chunks of 64 MiB are made and freed on a thread of their own (`ChunkSupply`), answered by an event: the
  handheld spent 1.9 s of a PBR tour's frames in `vkAllocateMemory` (`research/2026-11-17-longest-frames.md`). The
  cap is the budget less what the process holds outside the arena, the frame's gap, the largest growth an essential
  table owes and one chunk in transit. Refused:
  pools a use, which starved one kind at its ceiling beside another's room; a take a texture, whose holes the
  handheld refused a thousand small takes beside (`research/2026-11-16-handheld-content-pool-fragmentation.md`).
- **A class's slab is the shortest power-of-two run of pieces that holds eight of its slots, a chunk at the
  most** (`SlotLayout::slabPiecesFor`), by the user's decision: the rule Linux's slab allocator sizes a slab by
  ([`slab_min_objects`](https://www.kernel.org/doc/html/latest/admin-guide/mm/slab.html), "how many objects must at
  least fit into one slab"). A slab stands at a multiple of its own length, as a buddy allocator places a block, so
  two free runs side by side are one of twice the length and the slabs the plan counts pack into its chunks with no
  piece between them. A class a chunk holds fewer than eight of is large, each slot a block of its own. Refused: a
  slab either a piece or a whole chunk, under which 21 classes of the handheld's arena held 63 chunks for 3414 MiB
  of textures, 618 MiB free inside them and most of it in ten classes of 4 to 39 textures; two lengths, 16 MiB or a
  chunk, which gave back less of it (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **A piece is a mebibyte, sixty-four to a chunk** (`SlotLayout::mPieceBytes`), by the user's decision: the granule
  under the slabs is small enough that the eight-slot rule sizes the slab of every class from 128 KiB slots up, as
  mimalloc's 64 KiB slices stand under its 32 MiB segment and a kernel's pages under its slabs. Refused: 4 MiB,
  sixteen to a chunk, under which 72 classes of a handful of slots each held a piece, 256 MiB of the desk's 655 in
  no slot under a cap the content filled; 256 KiB, priced at 35 MiB more, whose 256 pieces a chunk want the free
  runs kept by order as a buddy allocator keeps them, where the ledger walks a chunk's pieces; fewer slots to a
  slab, whose tails grow; and slabs of an exact length, as jemalloc cuts them, which leave no tail and do not pack
  by count (`research/2026-12-02-what-the-arena-holds-in-no-slot.md`).
- **A chunk past the plan is asked where an operation found no room and nothing could drain to make it**, the
  transit chunk where the arena holds the plan's, and more while what is held and one chunk fit the cap: the plan
  counts the slots it gives, and the slabs a class holds past those are holes no drain could empty. None is asked
  beside a chunk on its way, which is the room that want waits for. The chunk a drain emptied goes back while what is
  held stands past the cap. Refused: one chunk past the plan at the most, under which the handheld's flight stood a
  hundred meshes short for good.
- **What gives memory back never waits on the cap** (`ArenaBlocks::RoomUse`): an operation that leaves a larger
  slot than it takes, a lowering or a structure's tight copy, read off the two slots and not named by its caller
  (`Residency::ensureRoom`), is asked its chunk wherever nothing could drain to make it, whatever the arena holds, as
  the kernel opens its reserves to an allocation that "will allow more memory to be freed very shortly"
  ([`__GFP_MEMALLOC`](https://www.kernel.org/doc/html/latest/core-api/mm-api.html)). What takes memory, an arrival,
  a raise or a build, keeps the rule above. A chunk is asked only for a class the plan gives slots it has no slab
  for, one a close, so the arena comes to no more than the plan's chunks beside what stands, and a device that
  refuses one states its room as above. Refused: every operation held to the cap, under which a lowering waited
  for the room its own source held: a cap that fell on a full arena lowered nothing for good, and the handheld's PBR
  tour stood ten seconds at a crossing beside four lowerings and a texture come with no slot
  (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **One drain search for a run of any length** (`SlotLedger::drainFor`): every aligned run of the length wanted is
  weighed by the slabs that stand in it, a slab longer than the run among them, and the one whose slabs hold the
  fewest live bytes and fit elsewhere drains; where none empties yet, a slab its class has to spare, only where
  packing the slabs can leave such a run. So the arena comes to the packing the plan counts, moved a frame's copy
  share at a time, as VMA's defragmentation runs in passes under a byte limit and frees the blocks it emptied
  ([VMA](https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/defragmentation.html)). No new slab
  opens in a run that drains until it emptied or the drain was given up, which gives the run up whole: its free
  pieces are the shortest free runs there are, where a moved slot's class would open its slab and keep the run from
  ever emptying. Refused: a search
  a slab length at a time, under which a piece wanted beside chunk-long slabs half empty, and a chunk wanted beside
  one-piece slabs half empty, each found nothing to drain at a full arena.
- **An arena past its cap that holds a chunk past its plan gives a free chunk back, and where none is free drains
  one** (`ArenaBlocks::close`). A lowering stands where it found room, the transit chunk among it, and the chunks it
  left keep the slabs it did not touch. Refused: giving back free chunks alone, under which two chunks stood under a
  cap of one for good, neither free and nothing wanting the room that would have drained one
  (`RtxResidencyTest.aCapThatFallsOnAFullArenaLowersThroughAChunkInTransit`).
- **A refused block is the device stating its room** (`ArenaBlocks`). `vkAllocateMemory` answers
  `VK_ERROR_OUT_OF_HOST_MEMORY` as well as `VK_ERROR_OUT_OF_DEVICE_MEMORY`
  ([`vkAllocateMemory`](https://docs.vulkan.org/refpages/latest/refpages/source/vkAllocateMemory.html)), and both
  leave nothing half made: the plan is then held to what the arena held, and the device asked again after a wait that
  doubles, one block a wait. Refused: an ask every frame, which fails a 64 MiB allocation a frame beside a plan that
  lowers nothing; a throw on the supply's thread, which ends the game for what content was designed to be refused.
- **No operation of a hand-over gives back a slot the hand-over reserved** (`Residency::ensureRoom`,
  `NullDevice::give`): a structure a drain moved is copied tight, and a texture it moved replaced by its arrival, a
  hand-over later, so a copy reads what stood before its hand-over and no copy another's. A bake still reads a source
  its own hand-over stood, which the arrival records ahead of it. Refused: the move and the tight copy in one hand-over,
  a barrier between the two copies, which left the clone's slot before it was live: a picture's scene handed over while
  a drain waited on it stopped a debug build, and a release build's slab counted a live slot too few until the hand-over
  returned.
- **A drain takes a slab whoever owns its slots, and a scene is handed over while it holds room up**
  (`SlotLedger::drainFor`, `Residency::holdsRoom`), by the user's decision: each scene moves its own slots at its
  next hand-over, which the view queue gives a picture nothing draws (`ViewSchedule::handOverHolding`) as the world
  has one a frame, so no slot stands where nothing may move it and a plan that lowers an idle picture's content
  takes effect. Every frame that hands the world over hands such a picture over, a frame that only covers among
  them, and each hand-over moves its scene's own slots past another's, so a slab of two scenes' slots empties in
  one frame. A wait on a scene not handed over in `Residency::sSceneWaitsMost` frames ends: the drain is given up,
  room is asked as though nothing drained, and that scene's slots are no drain's until it is handed over again
  (`OwnerSet`); a drain whose class lost its room elsewhere is given up too. Refused: a drain of only what the
  draining hand-over may move, under which a picture's scene, handed over only as its picture was redrawn, held a
  slot in eleven chunks of the handheld's arena through a flight
  (`research/2026-12-02-arena-deadlocks-at-the-cap.md`); a wait with no bound, which on frames that covered and
  handed no picture over stood seven crossings of a flight their ten seconds, every other drain waiting behind the
  one; and chunks of a view's own, as .NET groups what is pinned
  "so they do not interleave with non pinned ones"
  ([pinned heap](https://github.com/dotnet/runtime/blob/main/docs/design/features/PinnedHeap.md)), which gives a
  chunk or two to a doll and leaves its slots where they stand.
- **What a row that rests is, is written once** (`ResidentRows`): the rest, the wake, the settling, the device's word
  and the slot's tenant, for the textures and the meshes alike; a release stays its table's, which alone knows what
  the row gives back, and the three policies that release are one body each over either table. Refused: the same
  five written a table, and the bound branching a table.
- **A slot is reserved until its operation ran, then live** (`SlotLedger`): committing at the reserve made a
  lowering's destination a drain's candidate in the hand-over that writes it. Refused: a barrier between two copies
  on the device alone, which orders the copies and still pays the second.
- **Residency walks every row a hand-over, and not the rows that moved**: checked,
  `research/2026-12-01-room-after-the-land.md`, a room's hand-over after the land costs 0.07 ms a frame more at the
  median and 0.2 at the 99th on the desk. Refused: fourteen passes turned into lists kept by change, for that.
- **One residency policy for the content**, by the user's decision: textures and static meshes follow one rule, the
  plan's. Content nothing names is kept while it fits nine tenths of what the demand leaves, the most lately held
  first, a texture at the level it stands or a level coarser, and its next take is its slot, as D3D12's residency
  model and VMA's budget treat a card (`research/2026-11-16-texture-uploads-and-host-memory.md`). The scene's row
  rests as long as residency stands it, **and no more of a table's rows rest than are held** (`SceneDesc::boundResting`,
  the user's decision, 2026-11-20), the oldest freed first a bounded number a hand-over, a bake's source kept while
  its bake stands: residency walks every row, resting ones among them, and a room after the land walked the land's 21 k
  where it held 6 k (`research/2026-11-20-handheld-rooms-resting.md`). Refused: textures alone; a limit per kind; a
  byte limit beside the cap, which two figures held to two ceilings; letting go of what rests at a change of
  worldspace, which leaves the land's own frames walking it.
- **On a unified device the host's caches and the device's rest compete**, by the user's decision: the host's yield to
  the device's memory by their own budget, and content resting on the device keeps no host copy. Refused: a fixed
  split; one order across host and device.
- **Not now: a resting allocation's priority lowered** (`VK_EXT_pageable_device_local_memory`): RADV lacks it, and it
  reaches no content placed in a shared block.
- **The geometry has one host copy, for one hand-over** (`MeshArrivals`): the reader packs a mesh into the device's
  form with its key and bounds on its own thread (`PackedStreams`), adoption copies it into the arrivals, and they let
  go once the device has it, as Unity frees a mesh's system copy once uploaded
  ([`Mesh.UploadMeshData`](https://docs.unity3d.com/ScriptReference/Mesh.UploadMeshData.html)) and Unreal drops a
  static mesh's unless asked
  ([`bAllowCPUAccess`](https://docs.unrealengine.com/4.27/en-US/API/Runtime/Engine/Engine/UStaticMesh/bAllowCPUAccess/)).
  The ground's mask weights follow the same rule (`ArrivedRuns`). What the buffers keep between hand-overs is bounded,
  enough for a crossing. Refused: the copy kept and trimmed to the live runs, which keeps the duplication on unified
  memory.
- **A static mesh is the one its content is**: filed under a digest of its arrays, so a resting mesh is found again by
  whatever reads the same geometry. A skinned or morphed mesh is a copy per instance. Refused: the drawable as the key,
  which matches only while its template lives.
- **The arena's blocks are counted whole**, the `A` of the cap, and what the process holds outside them as the driver
  states it: a block given back is room the cap sees at once, as the system backs it. Refused: ranges as held, which
  read a structure block's free runs as room the system held (`research/2026-11-18-handheld-rooms-and-device-memory.md`).
- **What drains is moved by the plan, a frame's copy share at a time**: a class with slots to spare drains its emptiest
  slab for another, a texture copied at its level and a structure cloned whole (`StructureCopy::Clone`), the
  placements naming a moved structure written again in the hand-over that moved it. A structure is copied only once
  its build has run, so no copy reads what another writes unordered, which hung the handheld's GPU when a move cloned
  a tight copy not yet written. Refused: a new block to move into, which gives nothing back; every block at once, a
  frame's worth of copies; a bias below every texture's want, as Unreal's `MipBias`, which lowers every texture for
  one and reads files again as it comes off.
- **A bottom level is built loose into its slot and copied tight into another once the device answers its size**
  (`BottomLevelStore`, `TightSize`), as RTXMU does; one built to be refitted is built where it stays. The world's
  structures arrive like any other, over hand-overs under the frame's triangle share, from the device's own
  geometry, so no host copy waits on a build. Refused: the world's build compacted before anything else, which held
  the whole world's loose structures at once; storages of their own beside the arena, whose blocks a texture could
  not take.
- Refused, by the user's decision: textures shared across scenes; 16-bit indices; one bottom level
  per template (`research/2026-10-22-instances-per-placed-model.md`).
- **The glossy lobe's images exist on every install**, by the user's decision, since a scan cannot see a map a model
  names in its own file.
- **`FrameRing` keeps two frames in flight.** The swapchain is made again once the drawable settles, and present fences
  are taken in either spelling of the extension, never both, as DXVK takes them.

### Chains and upscalers

- **`TraceChain` is everything one camera's trace writes at one extent**; the world has one, `PictureTracer` one for the
  interface's pictures. The denoiser's images exist only where its filter runs, and a channel only where its reader is.
- **`DisplayChain`**: bloom, exposure, glare, tone, debug lines. The glare fader and Night-Eye's lift come after the
  curve, as the rasterizer adds them, with `[Video] gamma`; the GUI draws after it.
- **A frame with no past is shown at what it meters** (`MeasuredExposure`, `exposure.comp`), by the user's
  decision: a load, a cut and a new world take the exposure their first frame meters, outright, Unity HDRP's rule at
  a history reset (`AdaptationMode.Fixed` where `resetPostProcessingHistory`). **That frame is traced and not shown,
  and the one after meters outright again** (`FrameTraced::mEyeLost`, `FramePast::afterEyeLost`): its trace read the
  exposure of the place before, which its glows are shown at and its fireflies held under, 165 times apart between
  a day and a room. One frame at the most on end, so a clock a script moves on every frame freezes no picture.
  Refused: a bright day's exposure to open from, the rule before, under which a teleport and a script's step of the
  clock stood a room near black for two or three seconds (GitHub #86, #87), and whose reason, a world half arrived
  on its first frame, went when a change of cells came to hold the game until what is near stands; the eye kept and
  closed at once where the frame meters brighter; a start by the hour and the place, which is a guess; a clock's
  jump alone keeping the eye, which leaves the teleport (`research/2026-12-02-the-eye-at-a-cut.md`).
- **What the eye sees of a glow, a sheet and an additive blend is shown at one value whatever the exposure**
  (`SHOWN_WHITE`), by the user's decision: Unity HDRP's emission at an exposure weight of nought and Unreal's
  `EyeAdaptationInverse`, with the exposure the frame is shown at, the frame before's or the one a run fixed ahead of
  the trace. The rasterizer clamps a glow into its lighting and adds a flame in display values, so they hold at every
  hour; held at a scene radiance they followed the exposure seven stops, a flame dim at noon and a mushroom's cap blown
  out at night (GitHub #80). What a glow lights by the bounce stays at the scene's scale: lit by the exposure, it would
  meter the frame it lights. Refused: an exposure weight between nought and one, a number chosen by eye; BeamNG's
  night roll-off of emissive exposure, which leaves the noon flame dim.
- **`Upscaler` is FSR's passes from AMD's headers or DLSS Ray Reconstruction** through the driver's NGX and the player's
  library, chosen by `[RTX] upscaler` (`off`, `fsr` by default, `dlss`); a `dlss` refused fails the start. Refused:
  an `auto` that falls back, which would choose for the player what a setting states.
- **DLSS means Ray Reconstruction**; Super Resolution is gone, as the RR guide says where RR runs SR does not.
- **RR's guides come from one pass**, as RTX Remix hands them, and it traces at the extents NGX gives the mode.
- **What a move makes again is one answer, `FrameTracer::movesTo`**, handed to the renderer, the chain and FSR.
- **What NGX allocates is frame memory the reserve counts**, measured off NGX's stats. Refused: NVIDIA's table as a
  constant.
- **A hazard among NGX's own commands on its own resources is NGX's**: a warning; one naming a resource of the
  renderer's still aborts.
- **Refused for RR**: water left unblended or split at random, and the demodulated channels dropped
  (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`).
- **Not handed to RR, and not measured**: a specular hit distance with its matrices, and the colour before transparency
  (the DLSS-RR programming guide, 4.1.8 and 4.1.9). An A/B under the PBR profile would decide them.

### The bounce

- **No reuse of the bounce**: ReSTIR GI's temporal and spatial reuse gained nothing once the denoiser kept a rare bright
  sample's light, and added bias.
- **Every eye hit traces its bounce**: a rate of a half raised noise and bias everywhere
  (`research/2026-10-03-bounce-rate.md`).
- **Several bounce rays a pixel, averaged** (`[RTX] bounce rays`), as NVIDIA's NRD sample averages its paths
  (`research/2026-11-01-bounce-rays.md`).
- **One bounce, no deeper path**, by the user's choice: a wall's albedo made a second bounce a tenth of the first,
  measured while vanilla colours were delit (`research/2026-11-05-room-ambient.md`).
- **Indirect lighting can be turned off** (`[RTX] indirect lighting`): off, a kernel apart (`unbounced.comp`) stands the
  ambient under one occlusion ray, so the bounce's registers are not paid for. Both sides' kernels are in the set a
  start draws with, since the setting changes at run time and a side made behind the start is a frame that waits
  for a kernel: one kernel of a cold start and none of a warm one.
- **A room's record is not its light where a bounce is traced**: a landing and an unbounced surface take fixed shares of
  the ambient, by the user's choice (`research/2026-11-05-room-ambient.md`).
- **`bounce` and `landing` dispatch a ray in turn**, so one ray holds the memory one bounce did.
- **A bounce's landing reads no normal map and takes its lobe as diffuse** (`lobeAsDiffuse`), a reflection's as well:
  the lobe's directional albedo at the landing's cosine and roughness in its diffuse, as Unreal's surface cache
  takes every hit as diffuse with a metal's reflectance added in (`EnvBRDFApproxFullyRough`) and its ray-traced path
  drops a material's normal map (the Ray Tracing Quality Switch). Its lobe held the landing a register tier up with a
  scene's maps (`research/2026-11-19-one-kernel-registers.md`). Refused: the lobe dropped, a metal black in the
  bounce; the normal map alone, which saved no register.
- **A landing's diffuse half keeps what its lobe did not reflect**, by the user's decision (2026-11-30):
  `albedo * (1 - E) + E` with the compensated directional albedo the code already holds, as Fdez-Agüera splits a
  surface's response between its lobe and its diffuse
  ([JCGT 8(1), 2019](https://jcgt.org/published/0008/01/03/)), so no surface returns more than it met. Mapped
  content's rooms are 0.05 to 0.16% darker for it (`research/2026-12-01-shading-once-a-surface.md`). Refused: the
  sum, which hands a bright rough dielectric up to a sixth of its albedo more at a cosine of a tenth; Unreal's flat
  `0.45 × SpecularColor`, which drops the landing's own roughness and angle and still takes nothing off.
- **A draw's azimuth goes through `phasorAt`**, as the waves' turns do: Vulkan bounds `sin` and `cos` to an absolute
  error of 2^-11 inside `[-π, π]` alone
  ([Precision of GLSL.std.450 Instructions](https://docs.vulkan.org/spec/latest/appendices/spirvenv.html)), and
  `TAU` times a draw reaches `2π`. Refused: `TAU * (u - 0.5)`, one subtraction, which turns every draw half round
  and so every picture's noise; a comment saying the draws need no bound.
- **A frame's rays take the next steps of the golden-ratio turn**, a stratified sample over time (Wolfe et al. 2022).
  Refused: a hash a ray.

### The denoiser

`denoise/` runs where the renderer filters the frame, each history held to the frame before's surfaces.

- **The bounce's diffuse light**: an accumulator held to a fast mean (ReLAX's clamp), a spatial variance for a young
  mean, a disoccluded surface taking the occluder's history (Zeng et al.'s dual motion vector), NRD's history fix,
  then SVGF's and ReLAX's wavelet. The composite puts the bounce back by the diffuse albedo, as the rasterizer's
  `D × lit + A × ambient`.
- **Where a lamp moved, came or went, the bounce's history is dropped by how much of the lamp's light changed there**,
  A-SVGF's antilag (Schied et al. 2018) with a gradient the host knows of exactly, from the two frames' lamps matched by
  place and not by index. Refused: the clamp alone, whose box is as wide as a frame's noise and let through the small
  change of a lamp carried at a walk; A-SVGF's gradients re-shaded from the samples, which would trace again what the
  host already knows.
- **The shadows**: FidelityFX's Shadow Denoiser over the sky's source and the lamps apart, its reach the penumbra's
  (SIGMA). **The glossy light and the layers**: temporal filters holding a slow mean.
- **A rare bright bounce is held to a ceiling of the frame's white and the rest dropped**, as Lumen's `MaxRayIntensity`
  and Omniverse's firefly filter hold it; a glow no lamp stands for lights only through the rays that find it. Refused:
  ReBLUR's ring on every history, which doubled the bias; the excess spread back (Zirr et al. 2018)
  (`research/2026-11-13-a-bright-emitter-in-the-mages-guild.md`).
- **A denoised frame nothing sums is composed in the wavelet's last level**, with no level written for a composite
  pass to read back; the composite stays for a frame nothing filtered, and a sum.
- **A frame with a sea composes in the cascade, and its split pixels are blended after it**, by the user's decision:
  as Quake II RTX interleaves its fields over one composed colour image
  ([`checkerboard_interleave.comp`](https://github.com/NVIDIA/Q2RTX/blob/master/src/refresh/vkpt/shader/checkerboard_interleave.comp)),
  here over the water's tiles alone (`SplitBlendPass`). Read from the composing level's own copy of its light and
  written to the frame, since a split pixel's neighbours split too and a blend in place would read what it writes.
  What it costs: a split pixel's terms are read back as halves, a store a pixel in the last level of a frame with a
  sea, a kernel and a pass. Refused: the composite pass on every frame of a cell with water
  (`research/2026-12-01-air-readers-and-split-blend.md`); the cascade composing only where the interleave is off,
  which no played frame is.
- **The glossy and the pane histories span half a second and at most 32 frames**, by the user's decision
  (2026-11-30): `LAYER_HISTORY_SECONDS`, their 32 frames at 60 frames a second, through the bounce's own
  `Rtx::HistoryLength`, so nothing moves at 60 or faster and a slow frame's trail is bounded, as NRD sizes every
  history ("maxAccumulatedFrameNum = accumulationPeriodInSeconds * FPS",
  [NRD's README](https://github.com/NVIDIA-RTX/NRD/blob/master/README.md)). What it costs: 6 to 10 frames of
  history at the handheld's frame (`research/2026-12-01-history-gathers.md`). The shadow's filter keeps its SDK's
  blend. Refused: the bounce's quarter second for all, 15 frames at 60, which the bounce measured clean only under
  its antilag; 32 frames at any rate, a trail of 1.8 to 3.2 s on the handheld.
- **A temporal filter matches its history's taps first and gathers them after** (`RTX_HISTORY_MATCH`,
  `RTX_HISTORY_GATHER`), each tap loaded once, and the shadow denoiser reads the accumulator's match for its
  nearest tap as for its four. Refused: one loop that matches and sums, a tier of registers on AMD's drivers for
  the accumulator and the glossy filter (`research/2026-12-01-history-gathers.md`); a loop a kernel, which five
  copies once wrote five ways (`RtxSourceTreeTest`).
- **A filter takes the arms' eye as the seven numbers it differs from the world's by** (`eyeOfPixel`), and the
  trace selects its eye whole (`eyeOf`): a camera selected whole a tap held both cameras through a filter's taps,
  and the seven selected in the trace were hoisted over its walk and held through it
  (`research/2026-12-01-history-gathers.md`). Refused: one shape for both, which costs one side a tier of
  registers whichever it is.
- **A history store selects each non-finite component to nought**, after the census counts it. The wavelet's wide
  level and the accumulator's feedback store without it: what they read is already made finite, their spreads are
  floored and `roundedToHalf` holds an infinity, so no test can be made to fail for want of it.
- **The shadow's levels and the wavelet's are recorded apart, each filter's in a run**: a zone is one stretch of
  commands, and a stage holding a level of each would be one zone, where every A/B of either reads `shadow`
  against `filterN`. Refused: the two as one loop of four stages, three drains of a frame's fewer.
- **A pass declares no shared tile it does not read**: what a workgroup declares is what lets another run beside it
  (`research/2026-11-13-amd-integrated-register-tiers.md`). The shadow filter walks its taps once for both fields.
- **The denoised frame is not bit-exact on every card**: on a high-end NVIDIA laptop GPU under a busy queue, the first
  wavelet dispatch after a pipeline drain sometimes differs by a half-float step at a few texels. Everything before the
  wavelet stays exact, and `FrameHashes` and `shot` allow for it (evidence in `8deca8c8f7`).

### The shaders

The trace is compute stages in one fixed order: `visibility` peels the eye's rays to a pixel's surface, `water` walks
the sea, `paint` resolves the layer a solid wears as its paint, `direct`, `media` and `panes` add the direct light, the
shafts and the layers, `bounce` and `landing` the bounce (or `unbounced` in their place), then the composite. Every ray
is a ray query.

- **Every stage is a compute dispatch on every device**: AMD's Windows driver drew a ray generation stage wrong from its
  second frame (`research/2026-10-19-amd-windows-driver-faults.md`). The fog's and the sprites' traces stay launches.
- **Few places a module starts a ray query** (`queryScene`): AMD's Windows compiler writes a whole traversal at each
  (`research/2026-10-19-amd-windows-trace-compile-memory.md`); a test holds each module's count.
- **A committed triangle's corners are read off the scene's vertices**, since AMD's Windows driver fetches them wrong.
- **No kernel spills past its ceiling, in any tuple** (`RtxVisibilityKernelsTest`): each driver's ceilings only fall,
  a row holding every tuple of its stage it names, as Mesa's CI keeps a driver's expected failures, measured on the
  shipped modules (`research/2026-10-22-amd-integrated-spill-ceilings.md`). Refused: a recorded figure a kernel and
  tuple, as Mesa's shader-db keeps, which keeps no reason and goes stale on the drivers not at hand.
- **Every pipeline captures its statistics**, the game's too, so a player's log names a kernel that spills
  (`research/2026-11-13-pipeline-statistics-cost.md`). A spill is scratch past what its driver holds at no cost, read
  as a lane's bytes (`research/2026-11-14-nvidia-register-spills.md`, `research/2026-11-15-radv-wave-tiers.md`).
  Refused: statistics only in a harness run, which left a spill on a player's card unseen.
- **A stage a kernel, in one fixed order**, the channels between them, as Quake II RTX traces its stages as passes: one
  kernel carrying every walk's record spilled (`research/2026-10-21-amd-integrated-stage-times.md`). Refused: a
  wavefront with queues; every point's light stored. The order is one table (`sStages`), which the record, the
  compile and the kernels' listing walk: how a row's dispatch is sized and which frames record it are the row's, so
  no stage is named where the stages are recorded.
- **Stages that share a zone open it once**, the hand-overs between them inside it (`recordStages`): a zone a row
  gave the direct light three queries a frame, and a report read the lamp lists' counters as the zone's
  (`research/2026-12-03-frame-memory-traffic.md`). Refused: a zone a stage, which splits the `direct` row kept
  records compare; a frame's queries added up by the harness, exact for a count and wrong for a ratio, which RADV
  declares in bytes as it does a size.
- **Set 0 is pushed twice a trace**, for the launches and for the stages (`TraceInputs::push`), where it was pushed
  and three sets bound a dispatch, twelve to thirty times a frame with the same contents: every kernel of a bind
  point is made against the one layout.
- **A stage's phases are loops of their own**, so only one walk's records stay live across a traversal
  (`research/2026-10-30-amd-handheld-stage-times.md`). Refused: `media`'s two marches as one loop, 2085
  instructions fewer and a tier of registers more on RADV, past its ceiling
  (`research/2026-12-01-media-water-sprites.md`).
- **`resolve` is one function, its phases in the order the registers were measured to allow**: they share a dozen
  locals, the material's and the mesh's rows read twice on purpose among them. Refused: a function a phase, eight
  or more parameters each and no place for why a row is read again past the stack.
- **A stage whose rays wait on no other's answer works out its light before the first one**, as NVIDIA's best
  practices ask.
- **A ray is asked at its turn, and what a traversal does not read is not held through it**: a gather keeps where its
  rays leave from and makes each ask at its turn, and a stage stores what it hands on ahead of its ray. A stage's
  registers are its waves (`research/2026-11-15-radv-wave-tiers.md`, `research/2026-11-15-fog-scatter-turns.md`).
- **The eye peels `PEEL_DEPTH` layers, 32, the first `PEEL_LAYERS` lit by rays of their own and the rest out of the
  froxels they stand in**, by the user's decision, as RTX Remix resolves 32 surfaces along a primary ray and lights
  what its unordered pass resolves out of its volumetric radiance cache: Glow in the Dahrk's window shafts, three
  copies of one two-sided fan whose texture's alpha peaks at 19, put a median of 12 layers and at most 18 on a side-on
  eye ray, and the fifth drawn as a solid drew a white sheet (GitHub #80). Refused:
  the layers past four gathered in one walk (hybrid transparency, Maule et al. 2013) by `gatherAlong`, whose colour
  is a cloud's and not `resolve`'s, a pane's glow blended in linear light thirteen times that sheet's; a walk
  resolving each candidate, a resolve held inside a ray query's loop; a deeper budget lit by rays, a ray set a layer.
- **A pane by its material is lit by rays of its own only as one of the first `PANE_RAY_LAYERS`, two**, by the user's
  decision: a pane's near face and its far one, where a faded actor keeps `PEEL_LAYERS` for a dressed person. A
  crystal's cluster, four to ten layers on a third of its pixels, gave back a fifth of what it cost the frame on the
  desk and the handheld, and moved by 0.09 of 255 on average (`research/2026-11-30-panes-and-paint-bench.md`).
  Refused: one, whose shards behind the near crystal the froxels lit brighter by up to 105 of 255; a shallower peel,
  which draws the crystals behind as solids and the window shafts' sheet again.
- **One traversal of the eye's peel keeps the `LAYERS_KEPT` nearest layers it meets, four**, Gribble et al.'s
  multi-hit traversal (JCGT 2014) in a ray query's candidate loop: a ray a layer walked the tree from its root for each
  and met every layer behind the one it answered again. Four gave a crystal's cluster back 7.1 ms of the handheld's
  frame (`research/2026-11-30-panes-and-paint-bench.md`). Refused: two, a quarter of eight's gain; eight, which cost a
  room of one layer a pixel 0.9 ms of the handheld's trace.
- **A stage takes what no ray answers ahead of its gather**: the solid's glow, the landing's and a layer's are
  stored or weighed before the lamps are walked, so the gather carries none of what it reads. Taken past it the glow
  held `direct` with a relief a tier of registers up on both AMD drivers
  (`research/2026-11-30-stage-records-and-stores.md`).
- **One stack of layers for both eyes** (`PaneStack`): the arms' layers are all met ahead of the world's and `over`
  is associative (Porter and Duff 1984), so the world's path stands in the arms' stack as the rest of its own ray
  would. Refused: a stack an eye, nineteen values more through every layer's resolve and rays, a wave of `panes` on
  both AMD drivers; the peel's queue in workgroup shared memory, which caps RADV's waves by its bytes and gained
  the handheld nothing over the one stack (`research/2026-11-30-stage-records-and-stores.md`). What it costs: on
  NVIDIA's driver `panes` steps down to 128 registers with more of a lane's local memory, under a hundredth of a
  millisecond of the desk's frame.
- **The trace stores only what no later stage stores for that pixel**: a solid's albedos and lift are `direct`'s,
  which resolves it, and stored by both they were four stores of nearly every pixel, 1 to 6% of the trace on the
  handheld. A branch on the record's kind, uniform across a tile of solids, and measured.
- **A frame's air is traced for its readers** (`VisibilityConstants::mAir`): `AIR_SCATTERS` where the fog has an
  extinction, `AIR_LIGHTS` where a lit puff or a surface seen through (`InstanceCounts::mSeenThrough`) takes its
  light from the froxels, and with neither the fog's three passes are not recorded and `fogVolumeAlong` answers
  clear air. The ambient's ray is cast for any reader, by the user's decision: cast for a lit puff alone, a layer
  past the layers' own rays took whatever fill the volume last held. A volume's history stands only behind a
  trace of its own (`AIR_HISTORY`), and the held lamp's ray is cast in every frame the passes run, since a
  history begun at its first reader left that reader dark while it filled. Refused, by the user's decision: a
  froxel's rays gated by what reads that froxel; the froxels past every surface of their tent left untraced, a
  third to a half of the grid outdoors by a reading, which a pixel looking through a gap narrower than a column
  reads, and which Unreal keeps experimental
  ([`r.VolumetricFog.ConservativeDepth`](https://indxzero.github.io/ue544cvarwiki/articles/r.volumetricfog.conservativedepth)).
- **The lobe's two channels are stored by a frame whose scene places a mapped material**
  (`ChannelWrites::mLobe`), and cleared once to no lobe where none does, as the puffs' channel is: every pixel of a
  vanilla frame stored two texels nothing read.
- **The eye's peel weighs a layer by its opacity alone and resolves what it ends on once, past its loop**
  (`layerWeightOf`); the layers' stage asks a hit's opacity the same way. Refused: the hit stored ahead of its resolve
  and read back.
- **A layer under the water takes its column's shafts from `media`**, the medium integrated once along the ray and read
  at each depth, as Frostbite's volumetrics light transparents (Hillaire 2015). Refused: a march a layer, which spilled;
  the closed form alone, which dims the shafts in front of a layer (`research/2026-11-12-panes-column-ratio.md`).
- **The landing and the sea's walk are stages of their own over the pixels and tiles that need them**
  (`research/2026-10-21-nvidia-stage-costs.md`, `research/2026-11-02-water-stage.md`); a walk resolves the surface it
  ends on once, after it (`research/2026-11-09-walks-resolve-once.md`).
- **What a hit fetches stands where it is read, past the ground stack's loop**, where a stage's registers peak; RADV
  sinks no load toward its use (`research/2026-11-13-amd-integrated-register-tiers.md`). Refused: the layers' frame
  made again in every tuple, which slowed the bounce of a scene with maps and no relief.
- **The surface a pixel is the hit the trace stored**, resolved again by later stages, as Falcor's visibility buffer.
  Refused: tracing the eye's ray again; the resolved surface stored, nearly twice the bytes.
- **The trace resolves none of the solid it ends on; `direct` resolves and shades it first**, its relief's march and
  the eye's channels with its light, as Burns and Hunt's visibility buffer shades once from the stored hit: the
  trace's registers are then its traversal's, 96 in every tuple on the handheld where the maps' held 128
  (`research/2026-11-19-one-kernel-registers.md`). Refused: a shading stage of its own, a second resolve a pixel for
  the same registers.
- **Every water pixel splits on two checkerboard fields**, one the mirror and one the bed, as Quake II RTX's
  `reflect_refract.rgen`.
- **The frame stored as two dense half-images** where the denoiser reads (`shaders/shared/fields.h`), and a pixel whose
  surface is one in both reads across them.
- **Work only where there is some**: `media` and `panes` dispatch indirectly over the tiles `visibility` lists,
  FidelityFX's classify and compact.
- **A kernel a class of tile, not a frame**: the trace lists each tile under the most its solids ask, off their
  material rows (neither maps nor a relief, the maps, a relief), and its layers likewise, and `direct`, `panes`, the
  bounce and the ambient's stage run a kernel a class over its list, as Uncharted 4's deferred pass runs a
  permutation a tile by its material features (El Garawany 2016): the Repack's rooms wear maps on a few tiles of
  every frame that compiles them in (`research/2026-11-19-one-kernel-registers.md`). Each class's dispatch waits on
  the one before, which wrote the same images. Refused: a branch on the material in one kernel, which holds the
  maps' registers on every tile.
- **A chain under a written image is one dispatch**: AMD's single-pass downsampler, its lanes sharing through
  shared memory alone (`FFX_SPD_NO_WAVE_OPERATIONS`), in the upscaler's two pyramids as well. Refused: a blit a
  level, whose drains raised the p99 (`research/2026-11-13-mip-chains-in-one-pass.md`); the downsampler's default,
  quad swaps between lanes, which stores to shared memory a neighbouring lane loaded with no barrier between them
  and takes a workgroup's lanes four by four for the quads, neither of which Vulkan promises, for no time a frame
  shows (`research/2026-12-03-downsampler-shared-memory.md`).
- **Exact numbers over smaller ones**: no f16 arithmetic, no snorm16 normals.
- **A surface's normal is a code of two twelve-bit fields** (`packSurfaceNormal`): an octahedral axis steps 0 to
  4094, the code stays under 2^24 and exact as a float. Refused: base 4095, which every tap of every filter took
  apart by a divide and a modulo for the one value an axis leaves unused, 3 to 6% of the shadow's and the wavelet's
  zones on the handheld (`research/2026-11-30-stage-records-and-stores.md`).
- **No reuse of direct light**: only the held lamps' visibility is noisy, which the shadow denoiser filters. What the
  frame before decides is which lamps each ray is drawn among, never the light.
- **The lamps' draw is two strata, their visibility one fraction**: the lamps the tile's rays reached most often the
  frame before and the rest, as Unreal's MegaLights guides its samples (Narkowicz and Costa 2025), each stratum weighed
  into one fraction by Heitz et al. 2018's ratio estimator, so the shadow denoiser blends across lists. Refused: a bit
  field a stratum, whose meaning moved with the list; ReSTIR's reuse with visibility; more rays, whose noise falls as a
  root (`research/2026-11-13-lamp-strata.md`).
- **8x4 invocations at 32 lanes**, AMD's advice for ray queries on RDNA.
- **Every driver draws its first frames on the full kernels**; the frame's own tuple compiles behind them and takes
  over, as Godot's ubershaders and Dolphin's hybrid mode do. Refused: every tuple ahead of the first frame, minutes and
  gigabytes at a first start. A tuple is a sea or none by the most a tile asks (`TraceTuple`), six and dense: a
  relief without the maps has no spelling.
- **A stage's tuples that its module reads alike are one kernel, known before a hand compiles**: which constants a
  module reads is its SPIR-V's to say, so the map from a tuple to the tuple that stands for it is made from the
  modules alone, and a hand makes each such kernel once (`TraceKernels`). Refused: the map found at run time, a
  hand waiting on the hand that claimed the same kernel.
- **A trace waits for its kernels once, where it asks its tuple** (`TraceKernels::tupleFor`), ahead of its first
  launch; every read of a kernel after that waits on nothing.
- **No class for what holds no state**: the stages' record and the sprites' launches are functions over
  `TraceKernels`, and the air's three passes are `FogVolume::record`, whose barriers already stand between them.
  Refused: a class of one method for each.
- **Specialization constants, not branches, remove what a frame or a tile cannot use** (`lib/variants.glsl`), only
  where the code they remove holds registers: the sea for the frame, and the maps and a relief for each class of tile
  past the trace ("A kernel a class of tile, not a frame"); the trace and the water's stage read the maps in every
  tuple, as they resolve no surface. The sun, the moons and a mod's maps are runtime tests, compiled into every kernel
  at no register on RADV and none on AMD's Windows driver but beside the sea
  (`research/2026-11-19-one-kernel-registers.md`). Refused: the sea a runtime test in one kernel, which on AMD's
  Windows driver cost a room a quarter of its landing and a fifth of `panes` for code it never runs.
- **A back face's normal is turned round, and groundcover's mirrored through the card**
  (`MATERIAL_GROUNDCOVER`), as Unity's HDRP sets a double-sided material's back normal by a mode of the material's:
  a groundcover mod authors its cards' normals pointing up as the ground's, nearly in the card's plane, which turned
  round point down on half the cards and drew them black (issue 59); upstream's groundcover shader lights both faces
  by them. Refused: mirroring every surface's, which facets a smooth surface seen from its back where its
  triangles' planes part; a back copy of each card wound the other way, the doubled triangles the fold removes.
- **A see-through hit's coverage is the diffuse's alpha alone**, its cut's too, though `objects.frag` multiplies the
  dark map's in: a dark map whose alpha falls below solid stands on one glow sheet of every content measured, and its
  read held 16 registers in every stage that walks past a pane (`research/2026-11-19-one-kernel-registers.md`). The
  eye's hit still takes the dark map's alpha. Refused: a constant for it, a tuple a frame for one sheet; a runtime
  test, a register tier on both AMD machines; a coverage image baked at load on the diffuse's coordinates, which that
  sheet's map, bound at another unit and size, is not known to share.
- **Every store of an image or float goes through the census** (`lib/census.glsl`): the harness's modules count each
  NaN or infinity a module stores, which `check` asserts away; the game's modules carry none. The device keeps the first
  such frame's images, deciding as the frame runs. Refused: a copy of every frame's images.

## Ownership

```mermaid
graph TD
    Engine["OMW::Engine"] --> Rtx["RtxRenderer"]
    RM["RenderingManager"] -.-> Rtx
    WM["WindowManager"] --> GuiRM["MyGUIRtx::RenderManager"]
    GuiRM -.-> VR
    Rtx --> Win["RtxWindow"]
    Rtx --> Mirror["WorldMirror"]
    Rtx --> Sky["SkyReader"]
    Rtx --> Views["ViewQueue"]
    Rtx --> VR["VulkanRenderer"]
    Mirror --> Scene["SceneDesc"]
    Mirror --> Ext["SceneExtractor"]
    Mirror --> Ring["CellStreamer (reader thread)"]
    Mirror --> Up["SceneUploader"]
    VR --> Dev["Device, Timeline, Graveyard"]
    VR --> FR["FrameRing"]
    VR --> Slots["SceneSlots → DeviceScene"]
    VR --> Chain["TraceChain"]
    VR --> Disp["DisplayChain"]
    VR --> Pics["PictureTracer"]
    VR --> Pres["Presenter"]
    VR --> Ups["Upscaler"]
```

Solid arrows own, dashed arrows borrow. `RtxRenderer` outlives the world, attached while `RenderingManager`'s
`WorldAttachment` stands. The interface's pictures are owned by the game's map and preview, and leave the queue with
them.

## A frame

On the host, in order:

1. The engine runs input, simulation and the update traversal as upstream, and describes the frame.
2. **Walk**: `WorldMirror` mirrors the graph into the `SceneDesc`, the cell ring adopts what its thread read, and the
   sweep drops what the walk did not meet.
3. **Hand over**: `SceneUploader` places, extends or rebuilds the backend's scene.
4. **Views**: queued pictures inside the interface are traced.
5. **Trace**: the host asks for the frame; the backend lays the world over the viewpoint and records the frame.
6. **GUI and present**: the host returns without waiting for the device.

On the device: the sea and the ripples, the sprites, the fog, the trace, the denoiser where it runs, the composite, the
upscaler, the display chain, the GUI, the present.

Four clocks drive a frame, each with one source: host time (the wall in play, a stated step in a measured run),
simulation time, game time and the sky's clock. The wall is read only to measure. A cut — a teleport, a worldspace
change, a time skip — resets every history.

## Threads

- **The main thread** makes every seam call, walk, submit and wait.
- **The cell reader** reads cells and lends them and their models to the frame.
- **The kernel compile** builds the full tuple before the first frame, then the other tuples while the game runs; a
  harness run waits for every tuple, so no frame changes kernel.
- **One-shot batches** (`Rtx::runInParallel`) join their hands before they return.

Every thread is a `std::jthread` started named; a pool asks each thread to stop before it joins any, and `OwnedBy`
asserts which thread owns a member. A worker that throws ends the process where it threw; a job carries an expected
failure to the thread that waits for it, as `std::async` does.

## Contracts

The code asserts the order of its steps (`Rtx::Stepped`, the phase machine), which thread owns what, the frames in
flight, that nothing joins a per-frame list after the hand-over, that every hold and slot is counted, and that
descriptor bindings follow their shared header.

Data the world supplies is never an assert. Configuration the renderer cannot run with throws `Rtx::InputError`; a
machine that cannot run the backend throws `Rtx::Unsupported`, naming what is missing; a device that refuses throws
`Rtx::DeviceError`. A lost device or a wait that never ends crashes where it was found, so the report shows it.

- **A run under a tool that holds the game up names its own hang limit** (`--hang-seconds`, which `omw heap` passes
  as nought, the user's decision), as Chromium's
  [debugging notes](https://chromium.googlesource.com/chromium/src/+/main/docs/linux/debugging.md) pass
  `--disable-hang-monitor` to a run under gdb or rr: heaptrack held a start's second without a frame for twenty
  (`research/2026-12-04-repack-heap-by-owner.md`). Refused: a pause over the start
  (`Crash::HangPause`, as Unreal's
  [`FDisableHitchDetectorScope`](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FDisableHitchDetectorScope)
  scopes a known wait), which hides a real hang of the world's or the scripts' start for a tool's sake; the recipe
  written down alone, which one run got wrong three ways.
- **A hang's dump is taken by the monitor from outside the game**, as Crashpad's `generate_dump` and Firefox's
  `HangMonitorParent` take one. Refused: the game dumping itself through a simulated crash; a signal or thread the
  monitor starts in the game, which waited on a loader lock the stall could hold.
- **Linux runs the monitor's own loop around Crashpad's server and handler**, as `handler_main.cc` builds it; Windows
  keeps `HandlerMain`, whose suspensions nest. The game names the monitor as its tracer (`PR_SET_PTRACER`).
- **The crash notes are a leaf library** (`openmw-crash-notes`): every error the renderer throws carries the thread's
  note, since by the fatal box it has unwound.
- **A replaced crash handler is logged, not taken back**: Crashpad offers no reinstall, and a driver's handler is the
  driver's to chain.
- **Every wait between the game and its monitor ends when the other side is gone**, as Crashpad's `SignalCrashDump`
  does, with a last-resort bound for a side that runs and never answers. Refused: a timeout a slow side passes.
- **The monitor holds the game by what no other process is handed** (`Platform::ProcessHold`): a pidfd, a handle on
  Windows, and on a Linux below 5.3, the release's AlmaLinux 8 floor, the id and the start time, as procps and polkit
  tell a process from the next to take its id. Refused: a hold of nothing answering that the game ended, which ended
  the hang watch a minute into every session there; no catcher below 5.3, which leaves that floor's players no report.
- **A file is read whole and written whole** (`Platform::readWhole`, `writeWhole`), as Rust's `std::fs` and Go's
  `os.ReadFile`: a temporary renamed over the target, as LLVM's `writeToOutput` and Chromium's `ImportantFileWriter`,
  synced for what a person keeps; a cache's entries keep their own digest.

- **A seam call that may not fail is `noexcept`**, the class's own stated rule and Core Guidelines E.12. Refused: a
  throw into `Engine::frame`'s catch, which logs it and repeats the cell change over a renderer stopped mid-frame.
  Not the interface's backend, whose one call under that catch leaves a texture sized with no slot, drawn as
  nothing and asked once: ending the game for an interface texture is the worse answer.
- **A contract every caller in the tree keeps is an assert, and a walk's arguments stay four**: a description built
  anew without its arrivals is `MeshArrivals::of`'s assert and no `Rtx::InputError`; the eye's jump is told before
  the walk (`setJumped`) and is no fifth parameter through some hundred call sites, for a span no walk reads after
  a throw that ends the frame.

## Harness and tests

`openmw-rtxtool` drives a real game headless. `RtxTool::Session` is both the engine's host and the renderer's run: it
places the world at a stop, moves the camera a frame at a time, holds the clock and the weather, and measures each
frame. The instruments (`instruments/`) know nothing of a world; the model (`model/`) is what a run visits and records,
and includes the instruments, never the reverse. `AGENTS.md` lists the commands.

| binary             | holds                                                    |
|--------------------|----------------------------------------------------------|
| `components-tests` | the core, the harness's parsing, the crash notes; any machine |
| `openmw-tests`     | the game side: the renderer, the mirror, the terrain     |
| `rtx-gpu-tests`    | what opens a device; fails without one                   |
| `crash-tests`      | every way a game ends, and the report the catcher left   |

- **A stop's own time begins on the frame after its world stands whole**: its clock is held from the move and its
  histories reset through the wait, so how long the world took to arrive moves nothing a stop shows. Refused: counting
  from the stop's first frame, under which two runs of one binary drew one place differently.
- **A tour's column is covered by a frame that lacks nothing, whether or not content arrived on it**
  (`Rtx::WorldLack::lacksNothing`, `TourWatch::ColumnSeen`), by the user's decision: no cell of its band to stand and
  nothing demanded standing nothing. A cell outrun then says the player saw an incomplete world through its whole
  column, and what the column's frames lacked. Refused: the frame a stop measures after (`WorldLack::isWhole`), on
  which nothing arrived either: while content waits for room nothing arrives, and when room comes it does, so a
  column whose stream never idled showed no such frame though nineteen of its forty-one lacked nothing
  (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **What a frame lacked of the whole world is one record with the two rules over it** (`Rtx::WorldLack`), which the
  game's frame report hands out and a stop's wait and a tour's watch read. Refused: the cells, the missing content
  and the arrival carried apart by each of the three, the rule written again over every copy.
- **The harness digests a mesh only where the host asks for digests** (`SceneDesc::keepDigests`, a run that hashes or
  describes the scene): each stream's digest and its triangles' are made as the mesh arrives, a mask's as it does, since nothing holds its
  geometry after. Refused: a digest of every mesh the game adds, which a game pays for and never reads; the device's
  buffers read back.
- **Every waiting loop of a test has a bound** (`Testing::WaitBound`), past which it fails naming what it waited for.
- **A tour asks the game a place to stand in the rooms it visits and in no other** (`WorldMap::mEyeIn`), by the
  user's decision: the game answers by loading the room, and has no way to let a cell store go, so the place of
  every room stood 1,038 MiB of the Repack loaded before the first stop, in every figure of memory a tour stated
  (`research/2026-12-04-repack-heap-by-owner.md`). Refused: the place read off the doors the map walks, a second
  copy of the game's rule for `coc`; a way for the game to unload a cell store, which holds what a save keeps.
- **A content's known findings fail no tour** (`files/rtx/expected/`), by the user's decision: a tour passes what the
  file names and reports each entry nothing met, as web-platform-tests' and Chromium's expectation files. Refused:
  refusals as costs, which a limit met every run would still fail; every refusal a fault, under which no mod list's
  tour could pass.
- **The hold is held to its own clock, and the zone around it is read and not asserted** (`queue-held`): Vulkan
  orders a timestamp after the commands before it ("the first synchronization scope includes all commands that
  occur earlier in submission order", "the second synchronization scope includes only the timestamp write
  operation") and lets it be written "at any stage that is logically later"
  ([Timestamp Queries](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps)), so a zone's
  start may trail the start of the work after it, and a zone no shorter than its loop is no promise of the API's.
  The loop leaves a step of its clock past the time asked and states its count less the step, since a reading
  stands up to a step under its time, and that the two clocks run at one rate is `RtxStressPassTest`'s, over two
  holds. Refused, by the user's decision: the zone held to the time
  asked, which AMD's Windows driver read 40 ns under once in five runs; a step read off the timer's readings to
  allow one of, which comes to that driver's tick of 10 ns by every reading of it; a fixed allowance, and one of
  15% as the rates' (`research/2026-12-01-hold-zone-clocks.md`).
- **Qt's painting pool is off under ThreadSanitizer**, since Qt is built without the sanitizer. Refused: a suppressions
  file, which hides a race rather than the pool.

## Where to look

| to know                                   | open                                                                                    |
|-------------------------------------------|-----------------------------------------------------------------------------------------|
| what the game asks of a renderer          | `apps/openmw/mwrender/renderer.hpp`, `sceneframe.hpp`                                    |
| how the ray tracer answers it             | `apps/openmw/mwrender/rtx/rtxrenderer.hpp`                                               |
| the walk, the sweep, the hand-over        | `mwrender/rtx/worldmirror.hpp`, `components/rtx/mirror/sceneextractor.hpp`, `components/rtx/renderer/sceneuploader.hpp` |
| what the scene is                         | `components/rtx/scene/scenedesc.hpp`                                                     |
| the cells past the active grid            | `components/rtx/mirror/cells/cellstreamer.hpp`                                               |
| what is computed from content, and cached | `components/rtx/preprocess/contentpreprocessor.hpp`, `contentpass.hpp`                   |
| the sky, the air and the sea              | `components/rtx/world/frameworld.hpp`, `mwrender/rtx/skyreader.hpp`                      |
| the surface model                         | `components/rtx/shaders/brdf.h`                                                          |
| what a frame is on the device             | `components/rtx/shaders/visibility.h`, `scene.h`                                         |
| the backend's frame                       | `components/rtxvulkan/vulkanrenderer.hpp`, `trace/tracechain.hpp`, `display/displaychain.hpp` |
| a scene on the device                     | `components/rtxvulkan/scene/devicescene.hpp`                                             |
| the light transport                       | `components/rtxvulkan/shaders/trace/` (`visibility.comp` and its stages), `lib/`         |
| the denoiser and the upscaler             | `components/rtx/frame/reconstruction.hpp`, `components/rtxvulkan/trace/tracechain.hpp`, `components/rtxvulkan/upscale/upscaler.hpp` |
| the GUI                                   | `components/myguirtx/rendermanager.hpp`, `components/rtx/renderer/guirenderer.hpp`       |
| the two hosts                             | `mwrender/rtx/rtxrun.hpp`, `apps/rtxtool/session.hpp`                                    |
| the pinned arithmetic                     | `components/rtxvulkan/spirv/spirvpin.hpp`                                                |
| the build                                 | `CMakeLists.txt`, `CMakePresets.json`, `tools/omw`                                       |
