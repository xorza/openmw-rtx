# The ray tracing renderer

How the ray tracer fits into OpenMW: its parts, who owns whom, the order a frame is made in, and the decisions behind
them. A decision is one bullet: the choice, what was refused and why, and its source. The headers hold the detail and
`docs/research/` the measurements; a change that keeps the shape does not change this file. The tree's own words (walk,
stand, hand over, hold, slot, run, ring, epoch) are in [`components/rtx/GLOSSARY.md`](../components/rtx/GLOSSARY.md).

## What the fork is

Upstream OpenMW stays the host engine: cells, references, physics, scripts, animation, weather, GUI logic. The ray
tracer draws the whole picture: visibility, shadows, direct and indirect light, sky, water and fog. Both renderers stand
behind one interface in one binary, and the game starts the ray tracer alone; the OpenGL renderer stays built so that
upstream's code merges as it stands, changed only by what `.notes/UPSTREAM.md` lists. The player's settings are in
[`settings.md`](settings.md), the build in [`build.md`](build.md).

The target is NVIDIA Turing and AMD RDNA 2 and later, through Vulkan's ray tracing. The light is filtered by the
renderer's own denoiser under AMD's FSR, or by NVIDIA DLSS Ray Reconstruction. Vanilla textures reach the trace as they
were painted; a PBR replacer's companion maps reach it too, and a vanilla scene draws the same whether or not the
renderer can read them.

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
  apps/rtxbuild                  what the build computes: shaders, tables
  apps/rtxtool                   the harness: drives a real game headless
```

A Vulkan fact in `components/rtx` or `apps/openmw` is a bug, and the link lines keep it out: the core has no Vulkan
header on its path, and the backend reaches Vulkan privately through volk, which loads the loader at the first instance,
so the game starts on a machine without one and says what is missing. Two places create a backend: `RtxRenderer` and
the harness. OpenSceneGraph stays the content loader whatever draws: the scene arrives as an `osg::Node` graph.

## The build

- **A shader's arithmetic is the build's**: every float operation the Vulkan specification leaves open is pinned and
  nothing is fused (`spirv/spirvpin.hpp`), so every compile of a module computes the same frame, at about 4% of the
  frame (`research/2026-10-22-pinned-arithmetic-cost.md`). The structures both languages read are headers that compile
  as C++ and GLSL, and each module's interface is held to the C++ beside it at load.
- **The game's shaders are compiled into it** as word arrays, as ANGLE compiles its Vulkan shaders in, so none is
  installed or read at a start. Refused: `#embed`, which MSVC lacks; an assembler's `.incbin`, a second route.
- **What a start would compute from no content is made by the build** (the blue noise, the fog's field, the specular
  albedo's table), each held to its maker by a test.
- **One program for every step the build runs** (`openmw-rtx-build`, a verb a step), as `llvm-tblgen` is one generator.
  Refused: a program a step.

## The seam: `MWRender::Renderer`

The one interface the game talks to; read its header first. The game describes each frame as a `SceneFrame` in the
content's own numbers, and pictures away from the eye (the local map, the doll, the world map) are seam types too.

- **Nothing below the seam is abstracted**: contexts, swapchains and acceleration structures belong to one renderer. A
  pure virtual is a question both renderers answer, a default body an empty answer one has no work for.
- **The ray tracer is the one renderer started**: any failure, `Rtx::Unsupported` included, ends the start in the fatal
  error box.
- **One presentation** (`Misc::Presentation`): each renderer draws at `[Video] resolution` and shows it scaled into the
  window; the GUI, the projection, the pointer and Lua read the frame from it.
- **A request answers its own refusal**: the call does the work or says why not, and modes and settings keep
  `RenderSupport`'s declaration, which the settings window and the launcher read. Refused: a post-processor accessor
  carrying the reason beside the null, which reaches its 29 upstream callers.
- **The frames are paced by `FramePacer`, which the renderer holds**, the host's clock and limit given in
  `RendererSpec`. Refused: the engine owning the pacer, which threads it through upstream's `WindowManager`,
  `LoadingScreen` and `RenderingManager`.
- **Who rings the water is decided above the seam and carried by the frame** (`WaterWakes`, `SceneFrame::mRings`), by
  the user's decision, as the frame's own rule has it: handed down rather than reached up for. Refused: a seam call
  for an actor that changed cells, which left the ray tracer asking the world inside its frame beside the Lua
  worker, with a list no test reached.
- **A seam call that may not fail is `noexcept`** (Core Guidelines E.12). Refused: a throw into `Engine::frame`'s catch,
  which logs it and repeats the cell change over a renderer stopped mid-frame.

## The game-side owner

`apps/openmw/mwrender/rtx/`. `RtxRenderer` drives each frame itself, with no viewer and no cull, through a phase state
machine every entry point asserts. `WorldMirror` mirrors the scene graph into the core's scene and runs the cell ring;
`SkyReader` turns the game's sky into the core's `WorldReading`; `ViewQueue` makes the pictures in the interface.

- **Two hosts, one renderer**: a played session and a harness run reach it through one record (`RtxSetup`), the host
  answering per frame what to sample, keep and report. `RtxSettings::derive` is the one derivation of the settings; the
  core reads none.
- **Settings apply at the next frame** (`PendingSettings`), so a rebuild that fails is reported there. Refused: a
  rebuild inside the settings window's call, whose failure ended the process.
- **Jumps are told by stable identity** (`SceneUtil::StableIdentity`). Refused: the node's address, which a new node can
  reuse.

## Loading

What the game reads from files (`components/resource`), changed for the handheld's memory and the preloader's re-reads
(`research/2026-11-15-content-reads-and-host-memory.md`) and kept in the fork by the user's decision. Each change to
upstream's code is recorded in `.notes/UPSTREAM.md`.

### The caches' budget

- **What is read from files is kept by a byte budget, least recently used first** (`Resource::CacheBudget`), across the
  template, NIF, image, shape and keyframe caches; an entry anything holds stays. Refused: a longer expiry, still
  unbounded; a fixed share a cache, as Unreal splits its pools, wrong for some content.
- **The budget is derived, and again every second**, from what the system leaves the process, with no setting. Refused:
  a figure read once at startup.
- **One sampler of the system's memory for everything that budgets by it** (`Resource::MemoryArbiter`): one reading a
  tick gives the caches' budget and, on a unified device, the device's bound.
- **What the system leaves the process is less what of the process is in swap** (`Platform::availableMemory`): the
  kernel counts what it freed by swapping the process out as available, so a budget read off `MemAvailable` alone grew
  by what it pushed out.
- **The heap's free memory is the caches' room, and an evicted value dies off the lock and off the frame**
  (`Platform::heapHeld`): read through glibc's `malloc_info`, since `mallinfo` wraps past 2 GiB; nothing on Windows,
  whose `HeapSummary` walks the heap under its lock
  (`research/2026-11-18-device-memory-as-the-system-counts-it.md`). Refused: a trim on a timer.
- **Between two reads of the heap its free memory is carried by the caches' own flows** (`CacheBudget::takeFlows`), by
  the user's decision. Refused: the heap read every second, 11 ms a read on the handheld with every allocating thread
  waiting (`research/2026-11-20-heap-report-read-time.md`); the figure left as read, which no read corrects for half a
  minute.
- **A read of the system's memory that failed is not a system that states none** (`Platform::MemoryUnread`): the last
  figure stands.
- **No insertion waits on an eviction's destructors**: one lock for the thread that looks for room, which an insertion
  only tries, another for the destruction. Refused: one mutex over the look, the eviction and the destruction, which a
  miss on the frame's thread waited out.
- **What a hand gives back is dropped by that hand** (`BudgetedObjectCache::removeFromObjectCache`). Refused: the
  removal kept for the arbiter's tick, a second in no budget.
- **A cgroup's pages of files are room, active and inactive both, under the lower of `memory.high` and `memory.max`**,
  as the kernel's `MemAvailable` counts them ([cgroup v2](https://docs.kernel.org/admin-guide/cgroup-v2.html)). Refused:
  `inactive_file` alone, as `docker stats` subtracts it, which states what a container uses and not what it may take.
- **A large buffer never reaches an arena, and the arenas are four** (`Platform::tuneHeap`): the mapping threshold is
  pinned at 1 MiB, so a large block is given back whole whichever thread frees it
  (`research/2026-11-17-handheld-allocator-tunables.md`). Refused: other thresholds, which left more free; huge pages
  off; a second allocator.
- **One load a key in flight** (`BudgetedObjectCache::getOrLoad`), as Go's `singleflight`. Refused: a lock over the
  whole load, which serialises every thread behind the slowest file.
- **An archive is opened once and read by position** (`Platform::File::readAt`). Refused: a memory map, whose
  file-backed pages count against a handheld's memory.
- **A stream reads a request past its buffer straight into the caller's memory**, as libstdc++'s `basic_filebuf` does.
  Refused: a larger buffer, still two copies of every byte (`research/2026-12-01-model-reads.md`).
- **The navigator's tiles stand under the one budget and yield first** (`NavMeshTilesCache`, `Resource::EvictionTurn`):
  past the budget a tile nothing uses goes before any other cache's entry, being a read away in the tile store.
  Refused: a cap of their own; tiles and models in one order by use; an order by cost over size, which nobody measured
  (`research/2026-12-03-navigator-tiles-and-the-budget.md`).
- **A kept tile is filed under the tile store's key**. Refused: upstream's key, a copy of the recast mesh compared
  whole, 55 to 61% of what a tile kept.
- **A preload is a guess, skipped past the budget** (`CellPreloader`) and asked again later. Refused: waiting for room,
  which stalls the queue.
- **What the game builds from memory keeps the timer**: the land, the chunks, the physics instances, the materials.

### What an entry counts

The caches stated 64% of what their loads held on the Repack and state 97% with the decisions below, the counting
rules the user's (`research/2026-12-04-repack-heap-by-owner.md`).

- **An entry's bytes are what it takes of the heap** (`resource/entrybytes.hpp`): its data by its own arithmetic, the
  objects that hold it by the block the allocator gave each, as Firefox's memory reporters ask the allocator. Shared
  bytes are stated in the one cache that owns them. Refused: allocations counted around a load, as Unreal's Low-Level
  Memory Tracker tags a scope, which replaces the binary's `operator new`.
- **An object of an entry states what it holds past its own block** (`Resource::HeldBytes`), as Firefox's
  `SizeOfExcludingThis`; what two objects share is stated once (`Resource::SeenBlocks`), as Servo's conditional size.
  Refused: a table of the record types that hold keys, which misses a type until it learns it.
- **A tree is counted a node a value, by what its library asks of the allocator for one** (`Resource::treeNodeBytes`).
  Refused: the node modelled, as Chromium's estimator models libc++'s, wrong for libstdc++.
- **A template's count leaves out the lists its nodes and drawables keep of each other**, 2.2 MiB of 242.3. Refused: an
  accessor added to OpenSceneGraph for it.
- **What `std::make_shared` made is not counted**: the block is the library's, which neither glibc nor Windows states
  from a pointer into it. Refused: the block modelled; upstream's calls made plain `new`.
- **A skinned or a morphed drawable makes the geometries it poses into at its first cull** (`SceneUtil::RigGeometry`,
  `MorphGeometry`): a template, which nothing culls, copied its source twice for nothing. Refused: an accessor through
  which the count states the copies, which keeps the bytes.
- **OpenSceneGraph is told of one graphics context**: every drawable, buffer object and texture keeps a list a context,
  32 long unless told. Refused: counting them.

### Textures and models from files

- **A model holds a texture's header, not its texels** (`Resource::ImageHeader`): texels are read through the header
  when wanted and let go once the device has its copy, as Unity drops a texture's host copy
  (`research/2026-11-16-texture-uploads-and-host-memory.md`). Refused: freeing a shared image's texels in place, which
  every reader would race.
- **A file is keyed once, where its texels are first read** (`Rtx::ImageDerivation`, `Rtx::FileKeys`): the header is
  made carrying the file's key and every fact a material asks, read in one pass (`FileFactsPass`). Refused: a key
  hashed from the texels at each ask; facts made at a material's first ask, which read the file again; a preprocessor
  a thread (`thread_local`), global state no owner bounds.
- **A model's geometry carries its fold from where the model is loaded** (`Rtx::ModelDerivation`), as Unreal's derived
  data rides its asset. Refused: the store's memory holding every shape for the frame, 222 MiB on the Repack.
- **A file whose stamp stands is a header with no read of it** (`Rtx::SourceIndex`): every source texture's shape and
  derivation are kept by path and stamp beside the store, as Git's index answers a file whose stat stands; a record is
  filed only of a file settled two seconds, Git's racily clean entry ([racy-git](https://git-scm.com/docs/racy-git)).
  Refused: a key of the file's bytes, which reads them.
- **A stamp is a file's size and both its times**, by the user's decision, as Git and ccache trust a file. Refused: the
  size and the modification time alone, which a copy restores.
- **The source index and the manifest are one mechanism, and written as the session goes** (`Rtx::StampedRecords`):
  records by stamp, aged out thirty days after a run last named them, written whole on the store's thread. Refused: a
  write at the owner's end alone, which a crash or a kill never reached; a journal, a second format and a compaction;
  a flat layout and a file laid on the store's thread, for 2.5 MB of the Repack's 7.8 and a 3 ms lay once in thirty
  seconds of a session that reads new files (`research/2026-12-06-the-source-index-held-and-laid.md`).
- **The index is a map of its keys' records, laid whole under its lock by whichever thread files the first record after
  the interval** (`RecordWrites::claim`). The Repack's holds 22,844 keys in about 7.8 MB and is laid in 3 ms on the
  desk, at the most once in thirty seconds of a session that reads a file no session read before
  (`research/2026-12-06-the-source-index-held-and-laid.md`). Refused, each measured first: one buffer of names, one of
  keys and one of records, which gives back 2.5 MB for an index of its own; laying on the store's thread, which leaves
  the lock a reader waits on and a callable that outlives the index it reads.
- **Texels read through a header are held to it where they are read**, one check at the one boundary. Refused: asserts
  past the read, on data the world supplies.
- **A size the content states is checked where it enters and failed as content is**: a request past the pool's
  largest buffer fails through its hand (`FeedFailed`). Refused: an admission value of its own, a second way for
  residency to file a refusal; a reserve answering nothing, which reads as no room and is asked again each
  hand-over.
- **A chain the system's memory has no room to make defers its request, and a failure is the file's**
  (`FeedDeferred`): a file the trace reads as it stands is handed over so, and one it cannot is asked again after a
  wait that doubles to `ArenaBlocks::sAskAgainMost`, standing meanwhile as it stood. A change of cells does not wait
  for it and a picture kept does, by the user's decision: the loading screen brings no memory, and a tile painted
  with a stand-in is kept in the save. Refused: failing the row for its tenant's life, which made a moment's
  shortage the texture's for the session; a wait of two fields, a frame and a count, either set without the other;
  a wall clock, which a repeated run does not share.
- **A chain holds sixteen levels at the most, a side of 32768** (`sChainLevelsMost`), and a longer side is refused
  where it is described. Refused: a table sized to a header's word, which a crafted one sets.
- **Residency's one open frame is an assert and an order**, the hook called after the close. Refused: a scoped frame,
  whose close submits to the device and may throw; a clock of residency's own beside the loop's, for a lead of
  some 50 ms through a crossing against a hold of 500.
- **A lease gives its place back** (`LeasedPool`). Refused: a take and a give around the work, which a throw between
  them left counted for good.

### Residency

What of the content stands on the device, decided in the core (`Rtx::Residency`) and carried out by the backend.

- **Residency plans every texture, and the device stands what it is told** (`ResidencyDevice`), by the user's decision:
  a texture rises to its want and comes down for the arena's cap, by its tier, to a floor of 64 texels a side
  (`research/2026-11-20-memory-prices.md`), as Unreal's streamer takes a level off the textures it needs least.
  Refused: the backend choosing levels as its pools allowed, which allocated before it freed and refused for good at a
  full pool.
- **One residency policy for the content**, by the user's decision: textures and static meshes follow the plan, and
  content nothing names rests while it fits, its next take its slot. **No more of a table's rows rest than are held**
  (`SceneDesc::boundResting`, `research/2026-11-20-handheld-rooms-resting.md`). Refused: textures alone; a limit a
  kind; a byte limit beside the cap.
- **A raise and a lowering are held apart by two watermarks** (`Rtx::ResidencyPlan`), by the user's decision, as the
  kernel wakes its reclaim under a zone's low watermark and stops it above the high one. Refused: no raise within a
  chunk of the cap, which is every plan a lowering made.
- **A want that fell lowers nothing while there is room** (`ResidencyPlan::keepCache`), by the user's decision, as
  Unreal and Unity keep such levels. Refused: a level lowered to its want with room to spare, which came back as a read
  and an upload, 84% of a PBR tour's uploads (`research/2026-12-04-textures-raised-again.md`).
- **A texture stands from the level its nearest user asks**, by the user's idea, the shape of Unreal's streamer: no read
  takes a level finer than the primary ray's cone resolves at that distance. Asks follow the hold chain, placement to
  material to texture; a want that rises is taken at once, one that falls after half a second (`Residency::sWantHold`).
  A texture nothing asks has no want, which is not a want of level 0: demanded so it stands whole, and the want that
  follows is taken as it is, where one held as a fall from level 0 had the texture stand whole for that half second.
  Refused: a scan of the placements each frame; a feedback pass, which measures what a derived bound states.
- **A texture slot is room the content never reaches, and not a budget** (`TEXTURE_SLOTS`), by the user's decision:
  memory is residency's, and the array holds seven times the most a Repack-sized land names
  (`research/2026-11-24-texture-slots-by-reach.md`). Refused: 8192, which that land overflows.
- **A lack belongs to the hand-over of one scene** (`SceneLack`), and a picture waits on its own scene's alone
  (`Residency::isSettled`): a covered world waited on what the inventory doll lacked, which that wait never hands over.
  Refused: one count over every scene, filtered by each reader that remembers to.
- **A sprite's light bake is planned as one with its source**. Refused: the bake planned after its source, which
  starved it.
- **Texels come from a feed, taken in the order asked** (`TextureFeed`, `TextureHands`), so two processes stand one
  image on one frame. Refused: a table of prepared images the uploader polled, which landed in the order the threads
  finished.
- **A made chain is handed over in a buffer of a bounded pool, read a segment at a time** (`Rtx::BufferPool`), each
  segment's digest checked, as DirectStorage reads into a bounded staging buffer. Refused: a buffer allocated a read;
  reading into the staging memory, which is write-combined.
- **A request is admitted with the room its texels take** (`TextureHands::ask`, `BufferPool::reserve`), every request,
  a file whose own chain stands among them, by the user's decision: no thread waits on the pool, and a request with no
  room is asked again first. Refused: the front request let past the pool's most; completions taken as they finish; a
  second bound beside the pool (GitHub #77).
- **Residency walks every row a hand-over, and not the rows that moved**: 0.07 ms a frame at the median
  (`research/2026-12-01-room-after-the-land.md`). Refused: fourteen passes turned into lists kept by change.
- **What a row that rests is, is written once** (`ResidentRows`), for the textures and the meshes alike.
- **On a unified device the host's caches and the device's rest compete**, by the user's decision: the host's yield to
  the device's memory by their own budget, and content resting on the device keeps no host copy. Refused: a fixed
  split.

## The interface

MyGUI draws the whole interface, as upstream; only its backend changes. `MyGUIPlatform::GuiRenderManager` is the seam,
implemented by upstream's OSG manager and by `MyGUIRtx::RenderManager` over `Rtx::GuiRenderer`: an extent, a table of
textures and one call that draws triangles. A picture inside the interface is traced from a scene of its own, with no
history.

- **The interface is drawn in the present's submit, and in one of its own where the present takes no image**
  (`GuiDrawer::present`), so no frame defers the interface's vertices for a submit nothing makes, as a minimised
  window's did (GitHub #94). Refused: no interface on an unshown frame, which leaves a screenshot without it.
- **The frame a loading screen holds up is written through its texture's own lock, and the interface owns the texture**
  (`FrameReader::freeze`): the bytes a lock lends are the renderer's own. Refused: an image under a shared texture,
  which stood in main memory for the session, 33 MB at 3840 by 2160; a handle the renderer keeps, which ended the
  texture through an interface already gone, since the window manager ends first.

### A live scale and font size

`[GUI] scaling factor` and `[GUI] font size` apply while the game runs (`research/2026-10-31-mygui-font-lifetimes.md`,
`research/2026-10-31-mygui-list-line-height.md`).

- **Derived, not cached**: the fit is computed at every layout and compared with the last. Refused: one raster for the
  largest scale, always paid; a restart.
- **One owner, one call** (`Gui::InterfaceFonts::fit`), and **a font is rebuilt in place**, its handle kept. Refused:
  loading the fonts again by name, which leaves every text holding a deleted font.
- **Every font user is known by construction**: texts and lists stand in MyGUI's factories and enter a registry.
  Refused: a walk of the widget tree, which misses skin children and popups.
- **A window that keeps sized rows lays them out again** (`WindowBase::refitText`). Refused: rebuilding the whole
  interface, which loses every window's and Lua element's state.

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
| `mirror/`           | the walk from the scene graph, how it reads a surface and a lamp; a model's template in `templates/`, the cell ring in `cells/` |
| `prepare/`          | the loading screen's walk of every model the content names into the store |
| `environment/`      | the sky read out of the content files                                    |
| `view/`             | the pictures traced away from the eye                                    |
| `tables/`           | what makes the tables the build computes once and compiles in            |

- **`Rtx::Renderer` is one traced image, whichever API makes it**; each call is worth a whole scene or frame, never an
  instance or a pixel.
- **A null backend** (`OPENMW_RTX_BACKEND=null`) keeps every promise and draws nothing, so CI runs upstream's
  integration tests through the ray tracer's whole game side, as Unreal's `-nullrhi`. Refused: a third
  `MWRender::Renderer`, which tests none of it; lavapipe, which lacks an extension the backend requires.
- **`Rtx::SceneDesc` is everything a backend needs of a world.** It appends and deduplicates, and a slot is never
  renumbered, so a hit reads it as its index. `Rtx::SceneExtractor` mirrors an OSG subtree into it, its identity maps
  living across walks, so a still frame costs what moved; `Rtx::handScene` hands it to the backend once a frame.
- **The scene's space begins at the corner of the cell grid nearest the eye** (`Rtx::SceneOrigin::nearest`), in x
  and y, by the user's decision (GitHub #98): the device is handed a place less that corner, taken in doubles and
  narrowed once, so a float steps by under 0.001 units around the eye on any content, where a far land's own
  coordinates step by 0.0625 and a head hung on its bone moved a pixel a frame
  (`research/2026-12-05-a-far-land-on-a-float-grid.md`). A function of the frame's eye and of nothing before it, so a
  place's picture is the place's. Refused: the eye itself on every frame, as Unity's HDRP and Unreal's translated
  world space, which moves every top-level instance on every frame the eye does; doubles made of two floats in the
  shaders, as Unreal's and Godot's large worlds, which a top-level structure cannot take; the world's own coordinates.
- **A place in the world is a double wherever it is computed, moved or handed on**, upstream's physics and its scene
  node included (`.notes/UPSTREAM.md`, "Faults fixed"): a float holds one only in the format's record
  (`ESM::Position`), written by one narrowing, and about the frame's corner on the device. A direction, an offset, a
  velocity and an extent have no place and stay floats. Refused: the hand-over from the physics alone, which left a
  step's advance rounded to the grid, so a body a million units out walked 1.8% faster than the same body by the
  origin; the eye taken from the physics past its node, which leaves every walking body's node on the grid
  (`research/2026-12-05-a-far-land-on-a-float-grid.md`).
- **A reference owns its place** (`MWWorld::RefData::getWorldPosition`), as Unreal's and Godot's large worlds keep
  every object's transform in doubles, and its record's floats are narrowed from it for the game's readers and for a
  save. Refused: every reader retyped to the place, 217 lines of upstream's that gain nothing a distance shows; the
  scene node read back as the place, which a reference out of the scene has none of; the remainder of each move
  carried beside the record.
- **A world position is `Misc::WorldPosition`, a point and no vector**, as `std::chrono::time_point` stands beside
  `duration`, mp-units' `quantity_point` beside a quantity and euclid's `Point3D` beside `Vector3D`: two differ by an
  offset, one moved by an offset is a position, and nothing narrows it but a call that says so, as Unreal makes its
  double vectors' narrowing explicit — `SceneOrigin::about` for what is drawn, `narrowed` for a record. An `osg::Vec3d`
  becomes an `osg::Vec3f` wherever one is asked for and no warning sees it, which is how a place was narrowed on its way
  from the physics to a scene node with no line saying so. The type holds every place of the fork's code, of upstream's
  hand-over from the physics to the scene node and its trace to the ground, and of the seam's one call that takes a
  place, a strike on the water. Refused: `Misc::StrongTypedef`, which converts back to what it wraps and adds two
  positions; a position made of a vector unasked, lossless as that is, which lets a narrowed one back in unseen; the
  movement solver's own arithmetic, which adds and halves positions in seven lines and would be rewritten against every
  later merge; a type for a place about a scene's origin, which is every float the device takes; a second type for what
  is laid over the world in x and y, the ripples' window and the fog's drift, which stay `osg::Vec2d`.
- **A row is laid about the corner nearest its own place** (`InstanceRecord::mAbout`), as Unreal's `FLWCVector` is a
  tile and an offset, and the device takes the frame's corner off it where it reads the row (`GpuInstance::mTile`,
  `toplevelpack.comp`), a whole number of tiles: a frame about another corner writes no row. Refused: every row about
  the frame's corner, written again where the corner moved, which took a land leg's placing from 1.1 ms to 10.5 at the
  99th percentile on the desk (the same note); that corner held past the half tile to make the rewrite rarer, a hitch
  all the same and a picture that then depended on where the eye had come from.
- **What outlives a frame keeps its place in the world** (`Rtx::WorldTransform`), and what a walk describes anew is
  taken about the frame's corner. Refused: rows carried by the difference at a change, which rounds twice, so a row
  would hold the origins it had been through and two runs would draw two pictures.
- **A change of origin resets no history**: the eye's motion is the difference of two blocks' eyes and of the
  corners they are about (`FrameBefore::mEyeMotion`), and a lamp seen about another origin is the lamp it was
  (`LampChanges`). What is laid
  over the world — the fog's field, the cloud sheet, the rain's rings, the sea's tiles, the ripples' window — is
  handed where the origin lies on it, reduced in doubles on the host.
- **What the trace draws by is a placement's key, never its slot** (`MeshInstance::mKey`), as Cycles keys an object's
  random number by its name: the ring's slots follow its thread's timing, and two runs drew two pictures. Refused: the
  transform, which moves with an actor; a word of its own for the key, a register more in RADV's `media`.
- **A vertex's normal and colour are packed for the device once**, by the user's decisions: an octahedral normal with a
  "present" bit, the colour in half floats. Refused: `SNORM` normals with no "none", `UNORM` colours that clamp.
- **The tables a world fills and empties cell by cell are steady maps** (`Rtx::SteadyMap`): linear probing with
  backward-shift deletion, never rehashed on a frame. Refused: Boost's open-addressing maps, whose anti-drift rehashed
  a table short of its room; a node map, an allocation an insert; a dependency for it, by the user's decision.
- **A mesh's runs stand where they were placed** (`RunAllocator`). Refused: compacting, which moves live geometry and
  every device address built from it for holes the next mesh of the size takes.
- **`Rtx::ContentPreprocessor` is the one way anything is computed from the content**: every pass states everything it
  reads, which is the key its output is filed under in the content store.
- **A rule is a type of values in and values out, and what needs a device, a world or a thread calls it**
  (`TemporalTurns`, `StandWait`, `TopLevelPlan`, `contentCapOf`, `WaterWakes::decide`, the harness's `RunSequence`),
  as Bernhardt's functional core ([Boundaries](https://www.destroyallsoftware.com/talks/boundaries)), so each case
  is a row of a test. Refused: test doubles of the device or the world, which test the double.
- **A field list several walks need is one `constexpr` table of member pointers beside the fields**
  (`sMaterialMaps`, `sInstanceCountFields`), until reflection writes it. Refused: an X-macro; the list restated in
  each walk.
- **A chain's holders are the reference count its rule reads** (`ChainKeys`), less the sink's copies. Refused:
  counts kept by hand in the two resolvers, a second count of the same holders that a missed hold splits silently.

### The cell ring

`mirror/cells/` stands the world past the loaded cells, which rays reach: the ground, the statics as instances of
their templates, the lamps. A reader thread prepares cells and the frame adopts them.

- **The ring's files stand by the thread that owns them, in the order they include each other**: `templates/`
  beside it, what any thread reads of a model and knows no cell; `cells/read/`, what the reader thread is made from
  and what it makes; `cells/supply/`, the hand-over; `cells/`, the frame's. `RtxSourceTreeTest` holds the order and
  the fence. Refused: one flat folder, under which the loading screen's walk included a cell's world for a model's
  template, and the table and the supply included each other.
- **One table between the frame and the cell reader, a record a cell** (`Rtx::CellTable`), each read a stage under one
  monitor; the thread is `CellSupply`'s and the policy `CellStreamer`'s. Refused: request lists re-sent as the eye
  moved, kept in step by hand; one class of the thread, the lock and the policy.
- **The placer holds the cells and decides what of them stands, and three things beside it stand apart**
  (`ReferenceWord`, `GroundAdopter`, `RingAsks`), each stood up in a test with no reader's thread.
- **The ring adopts one cell a frame, and a flight faster than that keeps up with leaves the far rim behind**, counted
  (`AdoptionBacklog`, `research/2026-12-01-ring-adoption-at-speed.md`). Refused: a second cell on a frame the band is
  behind, the batch behind a threshold.
- **The reader runs at most `CellTable::sReadAheadMost` reads ahead of the frame**, and lends cells and models and
  nothing else. Refused: a ground texture's reading lent and given back, a fourth stream of returns.
- **No read waits outside a band, and a settled walk waits for the nearest read any band lacks**
  (`CellTable::retarget`, `findOwed`), by the user's decision, so the cell a settled frame adopts is the targets'
  answer and never the reader's clock; the kept ring keeps what the frame adopted. Refused: a read kept while the
  ring keeps its cell, adopted or withdrawn by whether the reader had filed it when the band moved; a wait for the
  eye's band alone, after which a predicted band's cell was adopted on whichever frame it arrived
  (`research/2026-12-06-a-settled-walk-waits-for-every-band.md`).
- **What the frame gives back is appended into room the reader made when it lent it** (`CellReturns::makeRoom`), so a
  publish reaches the heap for nothing. Refused: a list grown where it is appended, under the lock.
- **The world is whole before a frame shows it** (`Renderer::standWhole`), at a door, a load and a crossing alike:
  what the game stands for itself is waited for under covered frames, and the rest of the reach streams in behind.
  Refused: holding the whole reach, a loading screen that grows with it; holding nothing, which drew the player's own
  cell in stand-ins; the preload worker blocking until the ring stands; a timed hold.
- **What the game preloads is asked ahead** (`MaterialsAhead`), by the user's decision: the preloader tells the
  renderer each model it loaded, whose textures are held hidden at their floor until the cell's walk asks the rest.
  Refused: the textures known first as the game inserts a cell's objects, 90 to 220 ms of the handheld's frame; the
  cell reader resolving a cell's objects, the game's rule written twice
  (`research/2026-12-02-crossing-holds-for-what-the-game-inserts.md`).
- **A flipbook's every frame stands with its material** (`MaterialTable::setFrames`), so a turn shows a texture that
  stands, at a slot and a file a frame. Refused: each frame met as the flipbook turns to it, which drew the stand-in;
  the last frame held until the next stands (`research/2026-12-04-flipbook-frames-arrive-as-shown.md`,
  `research/2026-12-04-glow-sheets-and-flipbooks-at-rest.md`,
  `research/2026-12-04-flipbook-frames-and-the-preparation.md`).
- **What is counted as missing or coarse is what is shown** (`isShown`): the residents of `HoldTier::Shown` and above.
  Refused: every demanded tier counted, under which a crossing waited for what no frame shows
  (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **Ahead by upstream's predictions, hidden until in reach** (`Rtx::PredictedBands`), and **a target keeps the two
  centres nearest the eye** (`CellTarget::sCentresMost`), by the user's decision. Refused: every centre a band.
- **The bands follow the eye once it moved an eighth of a cell over the ground** (`CellStreamer::sFollowShare`): a
  retarget on every frame was half the ring's walk at a reach of thirty (`research/2026-12-01-ring-retarget.md`).
- **A cell's ground is held `Shown` inside the drawn reach, `Hidden` in a band past it and `Kept` past every band, and
  indoors the land rests.** Refused: the ring's whole hold live beside a room nothing of it is drawn in.
- **The ring is collected inside the world's walk, the walk told its frame at the call** (`WalkTold`, `WalkGuard`):
  what one call needs is its parameter and what it yields its return, as Core Guidelines I.1 and F.20. Refused:
  setters entered and left around the call, whose forgotten reset was a later walk's fault; a walk the caller
  sequences in three calls, to cut a cycle inside one unit.
- **A billboard the ring stands turns to the walk's eye on every walk** (`Rtx::facingEye`). Refused: the rotation its
  file was authored with, which snapped round when its cell loaded.
- **A reference the game moves to no finite place is held away and refused once.** Refused: the assert, on a place a
  script or a save supplies.
- **A held cell keeps one row a reference** (`HeldReference`): what the game says of it, what the size rule reads,
  its model, where the content stands it, its placements as one run and its lamp. Refused: a copy of each on every
  placement of every part, 136 bytes a part beside an index entry, written one by one whenever the game spoke.
- **A placement keeps its transform**, composed once where its cell is adopted, by the user's decision: a frame
  reads what it was handed. Refused: composing it at the stand, 64 bytes a placement less for 0.26 ms on the
  desk's worst walk of the Repack (`research/2026-12-06-composing-a-placement-at-the-stand.md`).
- **Refused in the ring, each measured first** (`research/2026-12-01-ring-retarget.md`): a held row's trim; cells let
  go a few a frame; a model's packed streams given back once adopted; rooms sized from the reach; a cache of what no
  cell holds, by the user's decision.

### The world a frame is told

`world/`: a `WorldReading` becomes the frame's sun, moons, sky, clouds, fog and water.

- **A weather's air is measured over its record's share of the reach** (`distantFogRamp`), by the user's decision, as
  MGE XE scales a distant fog (GitHub #89). Refused: the record's depth over the whole reach, an ash storm let through;
  the ring drawn in with the weather (`research/2026-12-02-a-storms-air.md`).
- **The weather's air runs as far as the world is built** (`fogAlong`, `fogFarthest`), by the user's decision. Refused:
  the air ended at the volume, sized when the reach was four cells.
- **A lamp with no body is not seen in the air** (`Shaders::lightSeenInAir`), by the user's decision: it lights surfaces
  and what stands in the air, and the fog turns none of it toward the eye (GitHub #92), as Unreal takes a fill light
  out of its volumetric fog. Refused: such a lamp out of the air's field whole, which darkened a cave's crystal; every
  lamp out of the air; an even phase (`research/2026-12-04-lamps-with-no-body-in-the-air.md`).
- **A Light spell's shadows open to its bearer's size** (`Rtx::makeSpellLight`), by the user's decision (GitHub #117):
  its falloff keeps the source its radius asks for. Refused: one smaller source for both, thirteen times the light at
  the bearer's feet at a magnitude of 181.
- **A lamp's shadows open to what glows in its model** (`SceneUtil::glowRadiusOf`), by the user's decision: the shapes
  that state an emission, or else the smallest one the light stands inside, and never wider than the sixteenth of the
  record's radius, which a flame of particles keeps. Refused: one cap for every lamp, which sharpens a brazier to a
  lantern's edge.
- **A night's cloud deck carries the content's own paint over its light** (`Rtx::nightCloudGlow`), by the user's
  decision (GitHub #118), at a share set by eye. Refused: a deck that passes more light, which changes the day and
  still shows no shape without a moon.
- **A constellation or a nebula lies by its mesh's texture coordinates** (`Rtx::readNightSky`), straight along the
  horizon or about the zenith. Refused: the mesh's triangles on the device, for sheets these two planes fit to a
  sixtieth of a tile, and one to a thirteenth.

### Materials

- **The surface is glTF 2.0's metal-roughness** (`shaders/brdf.h`); a vanilla surface is that model with no specular
  reflectance.
- **A vanilla colour reaches the trace as it was painted**, by the user's decision, as the OpenGL renderer and RTX Remix
  draw it. Refused: dividing out an estimate of the painted light, which took out the grime with it.
- **A model's vertex colour tints by its hue and a share of its brightness** (`VERTEX_COLOUR_SHARE`), by the user's
  decision, as RTX Remix's `rtx.vertexColorStrength`. Refused: the hue alone, which drops the grime; the colour whole,
  which darkens a corner twice.
- **A blend is a pane where a cut misstates much of its texture**, by the user's decision: otherwise a mask cut at a
  half. Refused: a texture reaching solid anywhere as a mask (GitHub #80); every texel of a mask met by its alpha, as
  RTX Remix, whose noise the user refused; a list of textures (`research/2026-11-30-blend-mask-statistics.md`).
- **A layer that lies on the solid behind it is that solid's paint** (`liesOn`), by the user's decision, as RTX Remix
  blends a decal onto its surface. Refused: every layer lit by a bounce of its own; a cache of the bounce in the
  froxels (`research/2026-11-30-blend-mask-statistics.md`, `research/2026-11-30-panes-and-paint-bench.md`).
- **A mapped normal's light fades by GGX's shadowing**, as Cycles (Conty Estevez et al. 2019). Refused: Chiang et al.
  2019, flat patches at a grazing sun (`research/2026-11-07-bump-terminator.md`).
- **The normals the content smoothed across a hard edge are split, each face taken as it is wound** (`CreaseSplit`).
  Refused: a face turned to the side its authored normal stood on, which lit Vivec's entrances from behind (GitHub #83).
- **A shadow ray leaves from the surface the vertex normals describe only toward the facet's terminator**, as Cycles
  weighs Hanika's offset. Refused: the lift on every ray, which took the sun past a ledge
  (`research/2026-11-19-shadow-lift-leak.md`).
- **A `_spec` map's blue is an occlusion on indirect light alone**, as Filament and Unity's HDRP read a material's
  occlusion. Refused: in the albedo, which darkens the sun (`research/2026-11-07-specular-map-blue-channel.md`,
  `research/2026-11-28-specular-occlusion.md`).
- **One specular layout, a classic map converted**, by the user's decisions, as Khronos converts specular-glossiness.
  Refused: the layout as a setting; every map read as metal-roughness.
- **An `_nh` map's relief is marched, as RTX Remix marches it** (Tatarchuk 2006), once by the trace and read back by
  every later stage. Refused: a max-mip quadtree; true displacement (`research/2026-11-08-height-map-range.md`,
  `research/2026-11-08-parallax-occlusion-techniques.md`, `research/2026-11-08-relief-cost-and-noise.md`).
- **A relief is marched in the frame of the sheet its texture is laid on** (`ReliefFrame`). Refused: the mesh's
  tangents, whose relief swam under a temporal upscaler (`research/2026-11-21-relief-frame-swim.md`).
- **A mod's detail, decal, bump and gloss maps are read as `objects.frag` reads them**, behind a material's bit and
  from a row of their own (`MATERIAL_MOD_MAPS`). Refused: a constant of their own, a tuple doubled for nothing
  (`research/2026-11-15-mod-maps-registers.md`).
- **A back face's normal is turned round, and groundcover's mirrored through the card** (`MATERIAL_GROUNDCOVER`).
  Refused: mirroring every surface's, which facets a smooth surface seen from its back.

### Content the renderer cannot use

Never an assert and never the end of a frame: readers answer with a `Result`, every refusal is reported once to
`Rtx::Refusals`, a refused texture draws as a stand-in, and anything else refused is left out.

- **State is read by what it does, not by its presence**: only a stencil test that can reject is unread.
- **An image file is read where upstream's reader reads it, and nowhere else**, by the user's decision: a DX10 DDS
  OpenSceneGraph has no case for draws the warning texture in both renderers. Refused: a reader of the fork's own,
  for content upstream cannot show.
- **Faces a wireframe draws are lines, left out as an `NiLines` is**, by the user's decision.

### Reconstruction

- **`RenderProfile` is what a run decides once, and `Reconstruction::resolve` the one rule** for who filters the light,
  the jitter, the noise source and the texture level bias.
- **Who filters the light follows what the upscaler takes**, a capability and never a vendor: the renderer's filter with
  no upscaler and under FSR, the upscaler under DLSS Ray Reconstruction
  (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`).

### The content store

What the preprocessor makes of the content is kept across sessions in `ContentStore::Store`, filled on the loading
screen.

- **An entry's file stands by one predicate** (`entryStands`), and a short one is written over by the rename a write
  makes, since a zero-length file is what an unsynced rename leaves after a power loss
  ([LWN](https://lwn.net/Articles/322823/)). Refused: a lookup deleting what it refuses, a write on the path that
  promises one `stat`.
- **The store is the game's input**: every form the renderer reads of a file is made on the loading screen and read in
  play; the game computes only a miss, through the same pass. Refused: a cheaper second path for a miss.
- **The store is filled on the loading screen, in the game's own process** (`Rtx::ContentPreparation`), by the user's
  decision. Refused: a child tool behind a pipe; a launcher tab, a second route.
- **The preparation's memory is dispatched**, by the user's decisions: the largest queued chain that fits the budget
  goes first and smaller ones backfill (EASY, Lifka 1995). Refused: a semaphore, which blocks on its head.
- **A job's keys say what it owes**: a chain made alone is admitted inside the preprocessor's run, after its key is
  noted and the store asked, so one not admitted leaves a key the store does not hold and its job is walked at the
  next start (`PreparationManifest::standingDigest`). Refused: a count of chains unmade beside the keys, a second
  statement of them; admitting before the lookup, which asked the system's memory for a chain the store held; a
  retry inside the run, which waits on memory nothing in the run frees.
- **The preparation is incremental by each file's stamp; the lookup is by content**, as ccache's direct mode: a lying
  stamp costs a miss, never a wrong answer.
- **The key is the content** (`ContentStore::Key`): the pass's name and version and every byte it reads. Refused: path,
  size and time, which a file inside a BSA makes quietly wrong.
- **A pass's version is held by a test** (`RtxPassVersionsTest`). Refused: the build's revision in every key, which
  empties the store at every build.
- **A texture pass states a version an encoding** (`ChainPass::sVersions`), and a chain's key holds its own
  encoding's: a change to what is made of a normal map leaves every colour's chain found. Refused: one version a
  pass, which made every chain again; a store kind an encoding, which leaves the chains filed under one kind
  unfound.
- **One file an entry, and every entry untrusted**, as ccache and Bazel's disk cache: a trailer with a digest, a
  mismatch a miss, a write a rename. Refused: SQLite, by the user's decision; a pack file a pass; a sync before each
  rename.
- **An entry's file stands in its kind's version's folder, and what no build kept makes is a folder retired by a
  rename** (`Store::start`), by the user's decision, as Chromium's disk cache moves a stale cache aside. A kind's
  version is the highest of its entries'. Refused: a sweep that read every entry's trailer, 463 s on a player's store
  (GitHub #95, `research/2026-12-04-content-store-sweep.md`).
- **A change of layout or of a kind's version takes over what it left as it was** (`Store::adopt`): an entry missed is
  looked for in the folder of each other kept build's version and linked into this build's, and the first store made
  in a layout moves the one before's folders into it under its own versions, as Chromium's simple cache upgrades in
  place and clears only with no path. Refused: an upgrade that opens every entry, the sweep again; a copy, which
  doubles the store; a move alone, which has an A/B make the entry twice; the layout moved by the store's thread,
  which a reader of a file beside the entries runs ahead of; the layout moved under the versions its marker states,
  which a store of 26.11 and one whose sweep under 26.12.0 never ended have none of. The stores of the two releases
  before read whole: `research/2026-12-05-the-last-releases-store-taken-over.md`.
- **The layout's version and an entry's format are two numbers** (`Store::sLayout`, `Store::sEntryFormat`), every
  format back to the oldest known read, as Chromium keeps its entries' version apart from its index's. Refused: one
  number, which had the move from 3 to 4 refuse files it did not change; leaving an entry of a newer format
  standing, which had the older build make it again at every start, where the newer reads the older's.
- **No hook converts a payload of the version before**: the build that changes a payload brings its converter and
  finds the older entries in the folder the store keeps, so nothing has to stand ready. Refused: a hook with no
  converter behind it.
- **The store keeps the entries of the last two builds' versions**, by the user's decision, so an A/B of two trees
  sweeps nothing; **a store kind is a number its folders keep** (`Rtx::sStoreKinds`), apart from a pass's order.
- **The frame asks the store nothing, and the store holds nothing in memory**: what a frame needs rides what it reads.
  Refused: the store's memory for the frame, 309 MiB on the Repack, loaded at every start.
- **No size cap**, by the user's decision: an evicted entry is one play computes.
- **The device's derivations stay at arrival** (the normal spread, the sprite light bake, the ground composite), and no
  acceleration structure is stored, as a driver update invalidates it.
- **The navigator's tiles in the content store** (`DetourNavigator::NavMeshTileStore`), by the user's decision: a tile
  is keyed by everything Recast builds it from, by value. Refused: SQLite; a key of model paths and transforms
  (`research/2026-11-10-navmesh-cache.md`).
- **The navigator's mesh holds an object where it last rested** (`TileCachedRecastMeshManager::settle`), by the
  user's decision: an object told elsewhere leaves its tiles as they were built, and once it has gone the rest time
  untold they are built once, from where it stands. Built from where each object stood at the moment, a tile under
  vanilla's floating scrap was built again 3.8 times a second for as long as its cell stood, 0.35 of a core at Vivec,
  and no two builds shared a mesh. Refused: out of the mesh while it moves, as Mononen, Unity and Autodesk have it,
  which is right where agents steer round what moves, and nothing here does; upstream's bounds an object has swept,
  which stopped under half the tellings; a kept heightfield or Recast's tile cache to make each rebuild cheap,
  rasterization being 22 to 30% of a build. The cost: what travels and never rests stays in the mesh where it last
  did (`research/2026-12-05-what-moves-under-the-navigator.md`).
- **A tile's mesh is built from what the mesh manager holds**, never from the shape as it stands: an animated shape's
  parts are read from the copies the manager keeps to tell a change, so a build made for another reason takes no pose
  in mid-motion. A shape's scale alone is read as it is, being Bullet's to keep.
- **A rest is `min update interval` of the world's own time**, which the world's step hands in: 250 ms, upstream's
  bound on how often a moved object rebuilds a tile. Refused: a wall clock, which takes a pause or a slow frame for a
  rest and makes two runs differ; one step untold, which a script that steps on a timer rebuilds at every step; a
  setting of its own.
- **A tile that holds what moved is never kept** (`RecastMesh::holdsMoved`), by the user's decision: a tile over an
  object that has rested anywhere but where it was added, as a door left open, is neither asked of the store nor
  written. Unreal keeps a baked
  mesh and applies what moves at run time, and Recast's tile cache its obstacles over cached layers. Refused: moves
  under the mesh's resolution not told, Unity's threshold, which changes the mesh and bounds nothing by itself; a cap
  on the store, which still writes them (`research/2026-12-05-the-navigators-tiles-over-eight-flights.md`).
- **Every other tile is kept, one that changed after it was first made too**, by the user's decision: a tile is
  keyed by what stands in it, and how its job came by it is no part of that. Refused: upstream's rule for its
  database, which never asked it for a changed tile nor wrote one: a tile at a cell's edge is changed by the cells
  arriving beside it at every crossing, and was built from nothing each time, half the worker's time over a flight
  and the frame's wait behind it (`research/2026-12-05-a-crossing-waits-behind-tiles-built-again.md`).
- **The navigator's worker serves what a wait stands on first** (`SpatialJobQueue::popAbsentCloserThan`), by the
  user's decision: the jobs of tiles the mesh lacks within the wait's distance by the sum of the axes go before
  every other at every take, so a wait finds its tiles done or next, and the job that ends wakes it. Refused: the
  mesh's absent tiles first by the straight line, which takes the eight tiles three along one axis and two along
  the other before tiles the wait stands on, 24.8 s of the waits over an empty store; upstream's draft
  [!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517), a filter the wait hands both queues while it
  lasts, which orders nothing until a wait has begun. Measured and not taken: a second worker by default, and the
  waiting frame running its tiles' jobs itself as a job system's wait does, either of which takes a tour's waits at
  a crossing from 97 ms to 71 to 89 (`research/2026-12-05-what-a-wait-for-the-navigator-holds.md`).
- **A navigator job posted while its tile's job is at work is held until that one ends** (`JobQueue::hold`).
  Refused: upstream's queue of it, where the worker took it while the first stood at the store's reader, found the
  tile locked and put it off by `min update interval`, the bound on how often a tile is built again: 510 to 544
  jobs a flight by 250 ms each with the worker idle, and a frame of 98 to 113 ms where a wait stood on one. Held,
  no queued job's tile is at work, so what a job was queued as, a tile the mesh lacks or has, holds until it is
  taken (the same note).
- **A navigator's mesh is asked whether it holds a tile, and nothing beside it keeps count**
  (`Job::mAbsentTile`), by the user's decision: a job is told when it is queued, by its own mesh, and the wait reads
  the jobs. Refused: upstream's set of present tiles in the updater, kept by hand where a job laid or lost a tile
  and missed where a tile was dropped as too far or an agent was given a new mesh, so that 98% of it was tiles no
  mesh held by a tour's end and a wait passed 675 to 745 tiles a flight; that set mended at those two places, as
  upstream mended it at a third ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598)), which leaves the
  copy for the next path to miss. Recast's tile cache answers likewise from what it has left to do
  (`dtTileCache::update`'s `upToDate`). The waits on arriving stand on 45% more tiles for it, 80 ms more a tour
  (`research/2026-12-05-what-a-wait-for-the-navigator-holds.md`).
- **A wait takes the navigator jobs it stands on out of their delay** (`JobQueue::flush`), by the user's decision,
  as the kernel's `flush_delayed_work` does for its waiter
  ([kernel.org](https://docs.kernel.org/core-api/workqueue.html)): `min update interval` bounds how often a worker
  builds a tile again, and held a frame for as long with the worker idle. Refused: no delay for any tile the mesh
  lacks, which leaves such a tile changed every frame built every frame; a wait that passes a delayed job, the
  loading that ends before its tile upstream's !5598 was merged against (the same note).
- **A navigator job is of a mesh's tile** (`DetourNavigator::MeshTile`), by the user's decision: the queued tiles,
  the tiles at work, the held jobs and the last updates are kept by the mesh and the position, the mesh by its
  owner as `std::owner_less` orders a weak pointer
  ([cppreference](https://en.cppreference.com/w/cpp/memory/owner_less)). Refused: upstream's key of agent and tile,
  under which a post for the mesh an agent is given at a change of worldspace, or when its last actor left and
  another came, was dropped behind a queued job of the mesh before; the manager cancelling a mesh's jobs where it
  replaces one, a call every such place must remember; the mesh's generation number, which is unique only by the
  manager's counter. A job of a mesh that is gone ends as it is taken, as before.
- **The navigator's delayed jobs are a heap by the time each is due** (`JobQueue::mDelayed`), by the user's
  decision, the one due the soonest at its head as in Java's `DelayQueue`
  ([Oracle](https://docs.oracle.com/en/java/javase/21/docs/api/java.base/java/util/concurrent/DelayQueue.html)).
  Refused: upstream's order of posting, in which a job's time is its tile's last update's and 61 and 68 of a
  flight's 113 and 119 delayed jobs left up to 176 ms late behind one due later; an ordered map, the kernel timers'
  structure, a node allocated on the frame thread for every delayed job (the same note).
- **A navigator tile with no mesh is kept as one** (`DetourNavigator::isEmpty`), by the user's decision: a build
  that ends with nothing to walk on is a tile of no polygon, cached and written as any other, and a build that
  failed is neither. Refused: writing whatever came back empty, which keeps one failed build for every session
  after; telling the two apart by Recast's error log, which its failed allocations in `rcCreateHeightfield` and
  `rcBuildContours` do not write; a mark of its own in the store, a second form of one answer. The tiles' folder
  went up a version and their keys did not, so a build before this one never reads such a tile and every tile it
  made is taken over as it is asked (the same note).
- **The game says at the add whether an object stands where the content placed it**
  (`DetourNavigator::ObjectPlacement`), by the user's decision, and one that does not is moved from the start: a
  cell entered again or a save loaded adds an object where a script left it, which the navigator cannot tell from
  the content's pose, and the game holds both. A reference no content file made has no placed pose and is moved.
  Refused: a tile's first write held until it has stood a while, a threshold set by hand and a queue of writes;
  every object whose record names a script, which marks each scripted door and container that never moves and
  misses what another object's script moves (the same note).
- **A cell reference says whether its pose and scale are the ones it was made with**
  (`MWWorld::CellRef::isPlacedAsMade`), by the user's decision: the game writes over both, a Lua teleport of a door
  its pose and `SetScale` the scale, which lives nowhere else, so the reference marks either written, and a save's
  reference is held against the content's at load, where both are in hand. Bethesda's later engines keep a
  reference's changes as a flag an aspect (`kMoved`, `kScale` in
  [CommonLibSSE](https://github.com/Ryan-rsm-McKenzie/CommonLibSSE/blob/master/include/RE/T/TESObjectREFR.h)).
  Refused: the content's pose and scale kept on every reference, 28 bytes each to read a move away and back as
  placed before the next load; the save's own rule of what changed, which marks a sixth of a new game's objects
  (`research/2026-12-05-what-moves-under-the-navigator.md`).
- **The running game goes on writing the navigator's tiles**, by the user's decision. Refused: a store written only
  by a bake before play, which no pose of a moment can reach and which costs every tile of every agent size up front:
  85 s on the desk for the default size alone, and a tour meets 22
  (`research/2026-12-05-what-moves-under-the-navigator.md`).
- **A quit asked under the preparation leaves the wait and stops it.** Refused: ending `Engine::go` early, a change to
  upstream's start.
- **The scene graph stays the renderer's one input**: the store holds what the mirror derives, not models.

### Texture chains

- **Every normal and data map's chain is rebuilt, and a colour file keeps its own**, by the user's decision: data
  maps' shipped chains are often wrong below level 0 (`research/2026-11-08-normal-map-chains.md`).
- **The filter is a box of the level above, a normal averaged as a vector**, in linear light for a colour, as Unreal's
  `SimpleAverage`; the spread measured from the finest level (Toksvig).
- **A normal map is whole in BC7, in one encoding**, by the user's decision: the normal in three channels, its height
  in alpha (`research/2026-11-09-content-preparation-cost.md`). Refused: BC3, a normal at 5:6:5.
- **A loose chain is whole in BC7**, by the user's decision.
- **Every chain the store keeps is whole**, by the user's decision, so a slot reads every level from the store and none
  from the file, for a twentieth more store (`research/2026-11-17-store-chain-forms.md`).
- **A BC7 file is read as it is, both BPTC spellings one format in the encoding its slot reads**, decoded by bc7decomp
  (`research/2026-11-30-bc7-decode-cost.md`). Refused: the file's `_SRGB` flag deciding. BC6H stays refused.
- **A BC7 file's chain keeps its finest as the file holds it**. Refused: the finest encoded again, a second
  generation of BC7's loss.
- **A block's alpha has one reader, rounded to the nearest byte, and BC2's and BC3's colour is four colours whatever
  the endpoints' order**, as
  [EXT_texture_compression_s3tc](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt)
  states both: the three-colour mode is BC1's alone, and DXT5's alpha is exact fractions over 7 and 5. Refused:
  rgbcx's `unpack_bc3`, which floors the alpha and takes BC1's three-colour branch; two bodies and a test that they
  agree; BC4 and BC5 through the rounded reader too, which moves every stored normal chain by under one step of 255
  and has no second reader to disagree with.
- **A coarser level is encoded on the host in the file's format**, through rgbcx and bc7enc, made faster where they
  stand (`research/2026-11-13-preparation-cpu-by-codec.md`). Refused: an encoder of our own; encoding on the device.
- **A file is read and its chain built on a worker**, a slot standing in until both land, and **a texture the device
  stands whole keeps standing while its file is read again**.
- **A ground composite is made only of layers the device stands whole.** Refused: rebaking a chunk once a late layer
  lands.

## The backend

`components/rtxvulkan/`. `VulkanRenderer` is `Rtx::Renderer` over Vulkan; its members are declared in construction
order. The folders keep the core's rule, in this order, with `VulkanRenderer` and the owners beside it over all of them.

| folder      | holds                                                                                                 |
|-------------|-------------------------------------------------------------------------------------------------------|
| `shaders/`  | the GLSL, by the folder of the pass that dispatches it; `lib/` shared, `shared/` the backend's headers |
| `spirv/`    | the pinning and the kernel digest, a library the build runs                                           |
| `device/`   | the device in four folders: `bringup/`, `memory/`, `queue/` and `diagnostics/`, in that order         |
| `pipeline/` | compute, graphics and ray tracing pipelines, and how a dispatch is sized                              |
| `frame/`    | the G-buffer a frame is traced into, its steps, and the digests and kept texels a test reads          |
| `texture/`  | the bindless array and the passes a texture is made with as it arrives                                |
| `scene/`    | `DeviceScene`: its tables, structures, skinning and sprites                                           |
| `denoise/`  | the denoiser: the accumulator, the wavelet, the shadow's filter and the composite                     |
| `trace/`    | `TraceChain` and its passes, the sea and the fog                                                      |
| `upscale/`  | `Upscaler`: FSR, ported, or NVIDIA DLSS Ray Reconstruction through NGX                                |
| `present/`  | the swapchain and the present                                                                         |
| `display/`  | `DisplayChain` and its passes                                                                         |
| `gui/`      | the interface's pass and textures                                                                     |

### The device

- **The device's folders have an order of their own**: what it is and how it is asked, the memory it holds, what the
  queue runs and lets go of, and what it says of itself. `Device` is declared in the first, over parts it names by
  forward declaration alone, and defined over all four, in `device.cpp`: everything holds the device, and it makes the
  parts of every folder. What a lower folder needs of a later one is a free function it declares and the later one
  defines, as a handle's burial is. Refused: one folder, whose memory and queue included each other.
- **The device holds the queue, the command pool, the `Timeline` and the `Graveyard`.** The timeline is the one clock,
  never read by the host on the frame path; the graveyard keeps what a submit may still read until the timeline passes
  it. Refused: a destroyer thread, its destroys measured cheap (`research/2026-10-22-crossing-worst-frames.md`).
- **A frame's epoch is what the last wait left**, by the user's decision: a slot is free on a frame the frames drawn
  decide, never the card's speed. Refused: a poll of the queue as a frame opens, which `repeat` cannot see.
- **A missing required feature refuses the device; an optional extension is taken whole or not at all.** A device is
  held to the widest workgroup and the most shared memory a kernel declares, past what Vulkan guarantees, and refused
  by name. Refused: the kernels narrowed to the guarantee.
- **A pipeline borrows its layout of the pass that made it** (`PipelineLayout`): the pipelines of one push block and
  one set share one. Refused: a layout a pipeline, sixty of one statement.
- **A channel is laid out once and rests in `GENERAL`, and a frame hands its channels over by one dependency**
  (`GBuffer::handOver`), where a barrier an image stated one order forty times a frame.
- **A zone states how often a frame opens it, and the timer holds it to that** (`frameOpensMax`). Refused: a bound on
  the frame's total alone, by whose slack other work was filed under a zone's name.
- **The loader's entry points, not the device's**: `volkLoadDevice` rebinds the process to one device, which the GPU
  tests' second devices would call through.
- **The pipeline cache is a file named for the driver and the shaders**, checked by a header of its own before the
  driver sees it, written whole or not at all.
- **Buffer markers in every build, NVIDIA's checkpoints on request** (`OPENMW_RTX_BREADCRUMBS`): the core asks for
  breadcrumbs, and the backend keeps the record that costs nothing whatever it is asked.
- **An owner of device objects buries them in one order, its destructor's**, and its move assignment is the destructor
  and then the move constructor (`takeOver`). Refused: a defaulted assignment, which ends members in the reverse order.
- **`FrameRing` keeps two frames in flight.** The swapchain is made again once the drawable settles, and present fences
  are taken in either spelling of the extension, never both, as DXVK takes them. Each spelling needs its own instance
  half ([EXT](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_swapchain_maintenance1.html),
  [KHR](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_swapchain_maintenance1.html)), so the instance
  enables both where it can and the device settles on one.

### Device memory

- **Left as they are in the backend, each looked at**: a pass's siblings as named members beside the barriers they
  feed, not an enum over an array; a pass recorded by its owner and through its own arguments, not a file or a
  struct apart; the waits ahead of a table's staged write, a comparison on an ordinary frame and where the frame's
  thread stands still otherwise; the shown image's pointer, cleared where the images the tests read move, the
  display chain owning none of them.
- **Host writes are staged on every card**, as D3D12's upload heaps split it. Refused: writes mapped into video memory,
  bounded by a window NVIDIA's Windows driver budgets at nought
  (`research/2026-11-10-host-writes-on-three-machines.md`); a shared device copy, which makes each write wait out the
  frame before it; a transfer queue.
- **Setup work is a batch written into the device's staging ring**, riding the next submit. Refused: a pool a frame
  slot.
- **Every staged write goes through `Uploads`**, which orders it behind the batch that carries it and asserts where one
  is left unordered; a batch's staged copy is its own. Refused: the copy open to every writer, each ordering its own.
  The waits ahead of a table's staged write stay where the frame's thread stands still when the device is behind.
- **The video heap's budget is a type of its own on the device's thread** (`MemoryBudget`), its cap a rule over counts
  with no device (`contentCapOf`). Refused: the budget's arithmetic among the allocator's blocks, where no test reached
  it.
- **Device memory is made off the frame where it can be kept**: a buffer that grows with its batch doubles within its
  room (`grownWithin`), and a staging block past the kept size goes back only once idle 600 submits, as jemalloc's
  dirty pages decay (`research/2026-11-17-longest-frames.md`). Refused: each made to its batch's size.
- **A buffer that grows is whole from its constructor and grows by one verb** (`GrowableBuffer::ensure`), under the
  growth it was made with. Refused: a verb a rule, chosen at each call.
- **Images used inside one stretch of the frame share memory** (`ImageArena`). Refused: a frame graph, whose other
  gains a fixed order does not use.
- **A texture's image and sampler stand apart, paired at each read**: AMD's Windows driver hung on a combined array
  (`research/2026-11-09-separate-samplers.md`).
- **No sparse residency and no defragmentation.** Sparse binding rounds every small texture up to 64 KiB pages and its
  bind cost is erratic; content stands in slots by size class, and a slab moves between classes where VMA would move
  live allocations.
- **Refused in the device's memory, each measured or looked at first**: trailing blocks given back; a view scene's
  texture array at its table's room; a growth owed by the heap its memory landed on; byte counts by the allocator's
  rounding.
- **Refused, by the user's decision**: textures shared across scenes; 16-bit indices; one bottom level per template
  (`research/2026-10-22-instances-per-placed-model.md`). **Not now**: a resting allocation's priority lowered
  (`VK_EXT_pageable_device_local_memory`), which RADV lacks.

### Content's memory

- **Content's device memory is one arena of chunks, cut into slabs by size class** (`ContentArena`, `SlotLedger`), by
  the user's decision, as memcached cuts its memory and moves slabs between classes. Chunks of 64 MiB are made and
  freed on a thread of their own (`ChunkSupply`). Refused: pools a use, which starved one kind beside another's room; a
  take a texture, whose holes refused small takes (`research/2026-11-16-handheld-content-pool-fragmentation.md`).
- **The arena's cap keeps room for one essential growth** (`OwedGrowth`), by the user's decision: the budget less what
  the process holds outside the arena, the frame's gap, the largest growth an essential table owes and one chunk in
  transit (`research/2026-11-16-device-memory-budgets.md`). Refused: every owner's growth summed, 410 MiB of the
  handheld's heap; no reserve.
- **The arena's blocks are counted whole**, and what the process holds outside them as the driver states it. Refused:
  ranges as held, which read a block's free runs as room
  (`research/2026-11-18-device-memory-as-the-system-counts-it.md`).
- **What a frame cannot go without is essential and never refused**; content stands in the arena under the cap, and
  nothing it holds is refused by the device but a block.
- **A refused block is the device stating its room** (`ArenaBlocks`): the plan is held to what the arena held, and the
  device asked again after a wait that doubles. Refused: an ask every frame; a throw on the supply's thread.
- **On a unified device the device and the caches split the system's memory** (`SystemShare`), by the user's decision:
  the device is held to what it holds and what the system leaves beside it, averaged over a minute, and what it gave
  back lately the caches leave it. Refused: the bound read each second; a fixed split; the kernel's pressure stall
  figures, which report a stall once it has happened.
- **A class's slab is the shortest power-of-two run of pieces that holds eight of its slots, a chunk at the most**
  (`SlotLayout::slabPiecesFor`), by the user's decision, the rule Linux's slab allocator sizes a slab by. Refused: a
  slab either a piece or a whole chunk, 618 MiB free inside the handheld's slabs
  (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **A piece is a mebibyte, sixty-four to a chunk**, by the user's decision. Refused: 4 MiB, which held 256 MiB of the
  desk's arena in no slot; 256 KiB; slabs of an exact length, as jemalloc's
  (`research/2026-12-02-what-the-arena-holds-in-no-slot.md`).
- **What gives memory back never waits on the cap** (`ArenaBlocks::RoomUse`): a lowering or a tight copy is given its
  chunk whatever the arena holds, as the kernel opens its reserves to what frees memory. Refused: every operation held
  to the cap, under which a lowering waited for the room its own source held.
- **A chunk past the plan is asked where an operation found no room and nothing could drain to make it**, and **an
  arena past its cap that holds a chunk past its plan gives a free chunk back, and where none is free drains one**
  (`ArenaBlocks::close`).
- **One drain search for a run of any length** (`SlotLedger::drainFor`), moved a frame's copy share at a time, as VMA's
  defragmentation runs in passes. Refused: a search a slab length at a time, which found nothing at a full arena; a
  new block to move into, which gives nothing back; a bias below every texture's want, as Unreal's `MipBias`, which
  lowers every texture for one.
- **A drain takes a slab whoever owns its slots, and a scene is handed over while it holds room up**, by the user's
  decision, with a bound on the wait (`Residency::sSceneWaitsMost`). Refused: a drain of only what the draining
  hand-over may move; chunks of a view's own.
- **A slot is reserved until its operation ran, then live**, and **no operation of a hand-over gives back a slot the
  hand-over reserved**: a copy reads what stood before its hand-over. Refused: the move and the tight copy in one
  hand-over.
- **The geometry has one host copy, for one hand-over** (`MeshArrivals`), as Unity frees a mesh's system copy once
  uploaded. Refused: the copy kept and trimmed, which keeps the duplication on unified memory.
- **A static mesh is the one its content is**, filed under a digest of its arrays. Refused: the drawable as the key,
  which matches only while its template lives.
- **A bottom level is built loose into its slot and copied tight into another once the device answers its size**
  (`BottomLevelStore`), as RTXMU does. Refused: the world's build compacted before anything else; storages of their own
  beside the arena.
- **`DeviceScene` is everything one scene is traced against**, the world's or a picture's. A table the host rewrites has
  a copy a frame slot; what only arrives is one copy written behind every frame in flight.
- **The glossy lobe's images exist on every install**, by the user's decision, since a scan cannot see a map a model
  names in its own file.

### Chains and upscalers

- **`TraceChain` is everything one camera's trace writes at one extent**; the world has one, `PictureTracer` one for the
  interface's pictures. **`DisplayChain`**: bloom, exposure, glare, tone, debug lines; the GUI draws after it.
- **The sprite list has room for the sprites no report has counted** (`SpriteListSize`), by the user's decision: twice
  what the last bin to report came to, and a 64th of the tiles for each sprite it had not counted, since a report
  lags the frames in flight and a cell arrives with its emitters in one. Refused: that share before the first report
  alone, which lands on a frame with no sprite; the share for every sprite on every frame, a thousand times a
  storm's entries; the list held at its cap, Nanite's fixed budget, 64 MB a copy
  (`research/2026-12-05-the-sprite-list-outgrown-at-a-cells-arrival.md`).
- **A frame with no past is shown at what it meters** (`MeasuredExposure`), by the user's decision, Unity HDRP's rule at
  a history reset; that frame is traced and not shown. Refused: a bright day's exposure to open from, which stood a
  room near black for seconds (GitHub #86, #87); a start by the hour and the place, a guess
  (`research/2026-12-02-the-eye-at-a-cut.md`).
- **What the eye sees of a glow, a sheet and an additive blend is shown at one value whatever the exposure**
  (`SHOWN_WHITE`), by the user's decision, as Unity HDRP's emission at an exposure weight of nought (GitHub #80).
  Refused: an exposure weight between nought and one, a number chosen by eye.
- **A lamp's own model is lit at the flame's scale near the flame and at the room's away from it** (`lampHeld`), by the
  share of its view the flame fills, the flame worth `SHOWN_WHITE` to the eye and `SUNLIT_WHITE` to a bounce, as a glow
  is (GitHub #123). Unity HDRP's light layers light a bulb apart from its fixture's light too. Refused: the flame's scale
  over the whole model, which darkened a candle's dish on a lit table; the model left out of its lamp's light, which
  leaves the wax dark. A light with no model, a spell's or a glow's, is no model's flame.
- **Night-Eye's lift is light the composite adds before the upscaler, at the glow's white** (`liftLightOf`), by the
  user's decision, and the meter takes it back so no exposure adapts it away (GitHub #106). Refused: the lift laid over
  the picture after the curve, which no upscaler reconstructed and which showed its jitter; vanilla's lift kept exact on
  a dark surface, which needs the curve's inverse; the composer's and the meter's reads skipped while Night-Eye is off,
  by the user's decision one path, at 0.09 ms on an integrated GPU
  (`research/2026-12-15-night-eye-lift-and-the-upscaler.md`).
- **`Upscaler` is FSR's passes from AMD's headers or DLSS Ray Reconstruction** through the driver's NGX and the player's
  library, chosen by `[RTX] upscaler`; a `dlss` refused fails the start. Refused: an `auto` that falls back.
- **DLSS means Ray Reconstruction**; its guides come from one pass, as RTX Remix hands them. Refused for it: water left
  unblended or split at random, and the demodulated channels dropped
  (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`). Not handed to it, and not measured: a
  specular hit distance, and the colour before transparency.
- **What NGX allocates is frame memory the reserve counts**, measured off NGX's stats. Refused: NVIDIA's table as a
  constant.

### The bounce

- **One bounce, no deeper path**, by the user's choice, and **every eye hit traces its bounce**
  (`research/2026-11-05-room-ambient.md`, `research/2026-10-03-bounce-rate.md`).
- **No reuse of the bounce**: ReSTIR GI's reuse gained nothing once the denoiser kept a rare bright sample's light, and
  added bias.
- **Several bounce rays a pixel, averaged** (`[RTX] bounce rays`), as NVIDIA's NRD sample
  (`research/2026-11-01-bounce-rays.md`).
- **Indirect lighting can be turned off** (`[RTX] indirect lighting`): a kernel apart (`unbounced.comp`) stands the
  ambient under one occlusion ray.
- **A room's record is not its light where a bounce is traced**, by the user's choice.
- **A bounce's landing reads no normal map and takes its lobe as diffuse** (`lobeAsDiffuse`), as Unreal's surface cache.
  Refused: the lobe dropped, a metal black in the bounce (`research/2026-11-19-one-kernel-registers.md`).
- **A landing's diffuse half keeps what its lobe did not reflect**, by the user's decision, as Fdez-Agüera splits a
  surface's response (JCGT 8(1), 2019). Refused: the sum, which returns more than it met
  (`research/2026-12-01-shading-once-a-surface.md`).
- **A draw's azimuth goes through `phasorAt`**: Vulkan bounds `sin` and `cos` inside `[-π, π]` alone.
- **A frame's rays take the next steps of the golden-ratio turn** (Wolfe et al. 2022). Refused: a hash a ray.

### The denoiser

`denoise/` runs where the renderer filters the frame, each history held to the frame before's surfaces.

- **The bounce's diffuse light**: an accumulator held to a fast mean (ReLAX's clamp), a disoccluded surface taking the
  occluder's history (Zeng et al.), NRD's history fix, then SVGF's and ReLAX's wavelet. **The shadows**: FidelityFX's
  Shadow Denoiser. **The glossy light and the layers**: temporal filters holding a slow mean.
- **Where a lamp moved, came or went, the bounce's history is dropped by how much of the lamp's light changed there**,
  A-SVGF's antilag with a gradient the host knows exactly. Refused: the clamp alone; gradients re-shaded from samples.
- **A rare bright bounce is held to a ceiling of the frame's white and the rest dropped**, as Lumen's
  `MaxRayIntensity`. Refused: ReBLUR's ring on every history, which doubled the bias
  (`research/2026-11-13-a-bright-emitter-in-the-mages-guild.md`).
- **A frame with a sea composes in the cascade, and its split pixels are blended after it** (`SplitBlendPass`), by the
  user's decision, as Quake II RTX interleaves its fields. Refused: the composite pass on every frame of a cell with
  water (`research/2026-12-01-air-readers-and-split-blend.md`).
- **The glossy and the pane histories span half a second and at most 32 frames** (`LAYER_HISTORY_SECONDS`), by the
  user's decision, as NRD sizes a history from seconds. Refused: 32 frames at any rate, a trail of seconds on the
  handheld (`research/2026-12-01-history-gathers.md`).
- **A temporal filter matches its history's taps first and gathers them after.** Refused: one loop that matches and
  sums, a tier of registers on AMD's drivers.
- **A pass declares no shared tile it does not read** (`research/2026-11-13-amd-integrated-register-tiers.md`).
- **The denoised frame is not bit-exact on every card**: under a busy queue the first wavelet dispatch after a pipeline
  drain sometimes differs by a half-float step at a few texels. Everything before the wavelet stays exact, and
  `FrameHashes` and `shot` allow for it.

### The shaders

The trace is compute stages in one fixed order (`sStages`): `visibility` peels the eye's rays to a pixel's surface,
`water` walks the sea, `paint` resolves the layer a solid wears as its paint, `direct` and `lamp lists` add the direct
light, `media` the shafts, `panes` the layers, `bounce` and `landing` the bounce (or `unbounced` in their place), then
the composite. Every ray is a ray query.

- **Every stage is a compute dispatch on every device**: AMD's Windows driver drew a ray generation stage wrong from its
  second frame, and answers no ray query in a pipeline that also calls `traceRayEXT`
  (`research/2026-10-19-amd-windows-driver-faults.md`). The fog's and the sprites' traces stay launches.
- **A stage a kernel, in one fixed order**, the channels between them, as Quake II RTX traces its stages as passes: one
  kernel carrying every walk's record spilled (`research/2026-10-21-amd-integrated-stage-times.md`). Refused: a
  wavefront with queues; every point's light stored.
- **No kernel spills past its ceiling, in any tuple** (`RtxVisibilityKernelsTest`): each driver's ceilings only fall, as
  Mesa's CI keeps a driver's expected failures (`research/2026-10-22-amd-integrated-spill-ceilings.md`). Refused: a
  recorded figure a kernel and tuple, which goes stale on the drivers not at hand.
- **Every pipeline captures its statistics**, the game's too, so a player's log names a kernel that spills
  (`research/2026-11-13-pipeline-statistics-cost.md`, `research/2026-11-14-nvidia-register-spills.md`,
  `research/2026-11-15-radv-wave-tiers.md`). Refused: statistics only in a harness run.
- **Few places a module starts a ray query** (`queryScene`): AMD's Windows compiler writes a whole traversal at each
  (`research/2026-10-19-amd-windows-trace-compile-memory.md`); a test holds each module's count. A committed
  triangle's corners are read off the scene's vertices, since that driver fetches them wrong.
- **A stage's phases are loops of their own**, so only one walk's records stay live across a traversal
  (`research/2026-10-30-amd-handheld-stage-times.md`). Refused: `media`'s two marches as one loop, past RADV's ceiling
  (`research/2026-12-01-media-water-sprites.md`).
- **A ray is asked at its turn, and what a traversal does not read is not held through it**: a stage's registers are
  its waves (`research/2026-11-15-radv-wave-tiers.md`, `research/2026-11-15-fog-scatter-turns.md`).
- **A stage whose rays wait on no other's answer works out its light before the first one**, as NVIDIA's best
  practices ask, and takes what no ray answers ahead of its gather
  (`research/2026-11-30-stage-records-and-stores.md`).
- **`resolve` is one function, its phases in the order the registers were measured to allow.** Refused: a function a
  phase, eight or more parameters each.
- **The surface a pixel is the hit the trace stored**, resolved again by later stages, as Falcor's visibility buffer.
  Refused: tracing the eye's ray again; the resolved surface stored, nearly twice the bytes.
- **The trace resolves none of the solid it ends on; `direct` resolves and shades it first**, as Burns and Hunt's
  visibility buffer shades once from the stored hit (`research/2026-11-19-one-kernel-registers.md`). Refused: a shading
  stage of its own, a second resolve a pixel.
- **The eye peels `PEEL_DEPTH` layers, 32, the first `PEEL_LAYERS` lit by rays of their own and the rest out of the
  froxels they stand in**, by the user's decision, as RTX Remix resolves 32 surfaces along a primary ray (GitHub #80).
  Refused: the layers past four gathered in one walk; a deeper budget lit by rays.
- **A pane by its material is lit by rays of its own only as one of the first `PANE_RAY_LAYERS`, two**, by the user's
  decision (`research/2026-11-30-panes-and-paint-bench.md`). Refused: one, whose shards the froxels lit too bright.
- **One traversal of the eye's peel keeps the `LAYERS_KEPT` nearest layers it meets, four**, Gribble et al.'s multi-hit
  traversal (JCGT 2014). Refused: two, a quarter of the gain; eight, which cost a room of one layer.
- **One stack of layers for both eyes** (`PaneStack`), since `over` is associative. Refused: a stack an eye; the peel's
  queue in shared memory, which caps RADV's waves (`research/2026-11-30-stage-records-and-stores.md`).
- **A see-through hit's coverage is the diffuse's alpha alone**: the dark map's read held 16 registers in every stage
  that walks past a pane. Refused: a constant for it; a runtime test.
- **A layer under the water takes its column's shafts from `media`**, as Frostbite's volumetrics light transparents
  (Hillaire 2015). Refused: a march a layer, which spilled (`research/2026-11-12-panes-column-ratio.md`).
- **The landing and the sea's walk are stages of their own over the pixels and tiles that need them**
  (`research/2026-10-21-nvidia-stage-costs.md`, `research/2026-11-02-water-stage.md`,
  `research/2026-11-09-walks-resolve-once.md`).
- **Every water pixel splits on two checkerboard fields**, one the mirror and one the bed, as Quake II RTX's
  `reflect_refract.rgen`.
- **The frame stored as two dense half-images** where the denoiser reads (`shaders/shared/fields.h`), and a pixel
  whose surface is one in both reads across them.
- **Work only where there is some**: `media` and `panes` dispatch indirectly over the tiles `visibility` lists,
  FidelityFX's classify and compact.
- **A kernel a class of tile, not a frame**: the trace lists each tile under the most its solids ask (neither maps nor
  a relief, the maps, a relief), and the later stages run a kernel a class, as Uncharted 4's deferred pass runs a
  permutation a tile (El Garawany 2016). Refused: a branch on the material in one kernel, which holds the maps'
  registers on every tile.
- **Specialization constants, not branches, remove what a frame or a tile cannot use** (`lib/variants.glsl`), only
  where the code they remove holds registers: the sea for the frame, the maps and a relief for a class of tile. The
  sun, the moons and a mod's maps are runtime tests (`research/2026-11-19-one-kernel-registers.md`,
  `research/2026-11-20-sea-kernels-cost.md`). Refused: the sea a runtime test, a quarter of a room's landing on AMD's
  Windows driver.
- **Every driver draws its first frames on the full kernels**; the frame's own tuple compiles behind them and takes
  over, as Godot's ubershaders and Dolphin's hybrid mode. Refused: every tuple ahead of the first frame, minutes and
  gigabytes at a first start. **A stage's tuples that its module reads alike are one kernel** (`TraceKernels`).
- **Stages that share a zone open it once** (`recordStages`). Refused: a zone a stage, which splits the `direct` row
  kept records compare (`research/2026-12-03-frame-memory-traffic.md`).
- **A frame's air is traced for its readers** (`VisibilityConstants::mAir`): with neither a fog's extinction nor a
  reader of the froxels' light, the fog's passes are not recorded. Refused, by the user's decision: a froxel's rays
  gated by what reads that froxel; the froxels past every surface left untraced.
- **A chain under a written image is one dispatch**: AMD's single-pass downsampler, its lanes sharing through shared
  memory alone. Refused: a blit a level, whose drains raised the p99; the downsampler's quad swaps, which Vulkan does
  not promise (`research/2026-11-13-mip-chains-in-one-pass.md`, `research/2026-12-03-downsampler-shared-memory.md`).
- **Exact numbers over smaller ones**: no f16 arithmetic, no snorm16 normals. **A surface's normal is a code of two
  twelve-bit fields** (`packSurfaceNormal`), exact as a float. Refused: base 4095, a divide and a modulo at every tap.
- **No reuse of direct light**: only the held lamps' visibility is noisy, which the shadow denoiser filters.
- **The lamps' draw is two strata, their visibility one fraction**: the lamps the tile's rays reached most the frame
  before and the rest, as Unreal's MegaLights guides its samples, weighed by Heitz et al. 2018's ratio estimator.
  Refused: a bit field a stratum; ReSTIR's reuse with visibility (`research/2026-11-13-lamp-strata.md`).
- **A held lamp's ray counts by its share of the light over its odds** (`HeldLamps::mWeight`): a glossy surface draws
  a lamp by its highlight too, and what the ray found stopped is of the diffuse light alone. A draw's share may so stand
  below nought, held over one span a frame (`packLampedShare`). Refused: the share clamped a draw, biased; a scale a
  pixel, which the denoiser's neighbours read by their own and light a lone lamp's shadow with; the diffuse light alone
  as the odds, whose highlights are fireflies; a second lamp and ray, dearer.
- **8x4 invocations at 32 lanes**, AMD's advice for ray queries on RDNA.
- **Every store of an image or float goes through the census** (`lib/census.glsl`): the harness's modules count each
  NaN or infinity a module stores, which `check` asserts away; the game's modules carry none.

## Ownership

```mermaid
graph TD
    Engine["OMW::Engine"] --> Rtx["RtxRenderer"]
    RM["RenderingManager"] -.-> Rtx
    WM["WindowManager"] --> GuiRM["MyGUIRtx::RenderManager"]
    GuiRM -.-> VR
    Rtx --> Win["RtxWindow"]
    Rtx --> Content["ContentPipeline"]
    Content --> Store["ContentStore::Store"]
    Content --> Hands["TextureHands (texel threads)"]
    Rtx --> Mirror["WorldMirror"]
    Rtx --> Sky["SkyReader"]
    Rtx --> Views["ViewQueue"]
    Rtx --> VR["VulkanRenderer"]
    Mirror --> Scene["SceneDesc"]
    Mirror --> Ext["SceneExtractor"]
    Mirror --> Ring["CellStreamer (reader thread)"]
    VR --> Dev["Device: Timeline, Graveyard, ContentArena"]
    VR --> FR["FrameRing"]
    VR --> Slots["SceneSlots → DeviceScene"]
    VR --> Frame["FrameTracer → TraceChain"]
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
3. **Hand over**: residency plans what stands, and `handScene` places, extends or rebuilds the backend's scene.
4. **Views**: queued pictures inside the interface are traced.
5. **Trace**: the host asks for the frame; the backend lays the world over the viewpoint and records the frame.
6. **GUI and present**: the host returns without waiting for the device.

On the device: the sea and the ripples, the sprites, the fog, the trace's stages, the denoiser where it runs, the
composite, the upscaler, the display chain, the GUI, the present.

Four clocks drive a frame, each with one source: host time (the wall in play, a stated step in a measured run),
simulation time, game time and the sky's clock. The wall is read only to measure. A cut — a teleport, a worldspace
change, a time skip — resets every history.

## Threads

- **The main thread** makes every seam call, walk, submit and wait.
- **The cell reader** reads cells and lends them and their models to the frame.
- **The texel hands** read or make the levels residency asks; **the preparation's hands** fill the store on the loading
  screen; **the content store's thread** writes entries and retires folders.
- **The chunk supply** makes and frees the arena's device memory; **the memory arbiter** ticks the caches' budget.
- **The kernel compile** builds the full tuple before the first frame, then the other tuples while the game runs; a
  harness run waits for every tuple, so no frame changes kernel.
- **One-shot batches** (`Rtx::runInParallel`) join their hands before they return.

Every thread is a `std::jthread` started named (`Platform::startThread`); a pool asks each thread to stop before it
joins any, and `OwnedBy` asserts which thread owns a member. A worker that throws ends the process where it threw; a job
carries an expected failure to the thread that waits for it, as `std::async` does.

## Contracts

The code asserts the order of its steps (`Rtx::Stepped`, the phase machine), which thread owns what, the frames in
flight, that nothing joins a per-frame list after the hand-over, that every hold and slot is counted, and that
descriptor bindings follow their shared header. A contract every caller in the tree keeps is an assert.

Data the world supplies is never an assert. Configuration the renderer cannot run with throws `Rtx::InputError`; a
machine that cannot run the backend throws `Rtx::Unsupported`, naming what is missing; a device that refuses throws
`Rtx::DeviceError`. A lost device or a wait that never ends crashes where it was found, so the report shows it.

- **A hang's dump is taken by the monitor from outside the game**, as Crashpad's `generate_dump` and Firefox's
  `HangMonitorParent`. Refused: the game dumping itself through a simulated crash; a thread the monitor starts in the
  game, which waited on a loader lock the stall could hold.
- **Every wait between the game and its monitor ends when the other side is gone**, with a last-resort bound. Refused:
  a timeout a slow side passes.
- **The monitor holds the game by what no other process is handed** (`Platform::ProcessHold`): a pidfd, a handle on
  Windows, and on a Linux below 5.3 the id and the start time. Refused: no catcher below 5.3, the release's floor.
- **A run under a tool that holds the game up names its own hang limit** (`--hang-seconds`), by the user's decision, as
  Chromium runs under a debugger with `--disable-hang-monitor`. Refused: a pause over the start, which hides a real
  hang for a tool's sake.
- **The crash notes are a leaf library** (`openmw-crash-notes`): every error the renderer throws carries the thread's
  note, since by the fatal box it has unwound.
- **The log's listener is assigned under the log's own lock**, by the user's decision, the lock every reader of it
  already holds (Core Guidelines CP.2): the harness swaps it while other threads log. Refused: an atomic or a second
  mutex about the listener alone; leaving a race one assignment wide.
- **A file is read whole and written whole** (`Platform::readWhole`, `writeWhole`): a temporary renamed over the target,
  as LLVM's `writeToOutput`, synced for what a person keeps.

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

- **A stop's own time begins on the frame after its world stands whole**, its clock held from the move. Refused:
  counting from the stop's first frame, under which two runs of one binary drew one place differently.
- **A stop is a place, a schedule and what it writes** (`RtxTool::Place`, `Stop`, `View`): a view, a film's key, a
  finding's place, the standing note and where a run was left are each a place, and a view the place and the route
  it flies. Refused: one `Stop` for all of them, whose schedule and actions a view could state and nothing read.
- **A stop's motion is one of standing, a route or a track, and its span one of frames, seconds or until closed**
  (`Motion`, `BenchSpan`), as `std::chrono` keeps a point apart from a length. Refused: optionals and a sentinel
  side by side, each reader deciding which wins.
- **A camera's path owns its points and a track is the path and when each point is passed** (`CameraPath`, `KeyTiming`);
  the path keeps whether a point was told to rest, which a track's facing stops at where its eye may stand still without
  one. Refused: keys that carried each eye beside a path built of them.
- **A verb's plan is a function of its line, and the run's host makes its folders, writes the settings and asks the
  process** (`HostedRun::mFolders`, `HostAsks`, `runHosted`), so every plan is made under test, with no engine, and
  leaves nothing behind. Refused: folders made where a run is planned and settings written where a command is
  framed, which a test of the frame then did too.
- **A run is a sequence of phases, one step a way a stop ends** (`RunSequence`), and a profile the upscaler cannot trace
  is refused as the renderer is made, of every run (`refusalOf`). Refused: the refusal where a tour plans, a traced
  frame too late.
- **An A/B ends at the first leg that ran under another premise than its side's first**, the sides held to one build,
  session and standing of huge pages, and takes the lower median of its legs, a figure some leg measured
  ([`statistics.median_low`](https://docs.python.org/3/library/statistics.html#statistics.median_low)). Refused: every
  leg tabled as one switch's difference; the mean of the middle two.
- **A run's record carries its premises, and `benchab.py` refuses two sides that differ in one**, as Google Benchmark
  writes a run's [context](https://github.com/google/benchmark/blob/main/docs/user_guide.md) beside its results; the
  refusal is ours. Refused: the report and the record each listing them by hand, which came apart.
- **A stop goes on from the one before only where that one was measured** (`RunSequence::followsMeasured`). Refused: the
  plan's word for it, which says nothing of a leg that was not flown.
- **A tour's column is covered by a frame that lacks nothing, whether or not content arrived on it**
  (`Rtx::WorldLack`), by the user's decision. Refused: the frame a stop measures after, which a column whose stream
  never idled never showed (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **A tour flies as the game streams, not settled**: settled, a hand-over stood 59 to 186 ms on the handheld's dense
  legs (`research/2026-12-02-a-tour-flown-settled.md`).
- **A tour asks the game a place to stand in the rooms it visits and in no other** (`WorldMap::mEyeIn`), by the user's
  decision: the game answers by loading the room, 1,038 MiB of the Repack before the first stop
  (`research/2026-12-04-repack-heap-by-owner.md`). Refused: the place read off the doors, a second copy of the game's
  rule.
- **A place's figures are what stood, the most and what was spent** (`RtxTool::BenchPlace`): a level read at the
  place's end, a peak over its frames, and counts that only grow, each read at its owner and differenced between two
  places (`RtxTool::Counters`), so the loading between them is counted; what the host hands the device is counted
  where every write of it is staged (`Batch::reserve`). Refused: sums over the frames a stop measures, which left out
  every frame the game stood covered for; a peak of the device's memory by use, whose report walks every allocation.
- **A run's record names the session that carried its picture** (`BenchHeader::mSession`), by the user's decision,
  and its report says a remote session's figures are not ones to quote, as a build with asserts and the validation
  layers are said: an AMD iGPU's six flights in a Remote Desktop session read as the machine's own until its sessions
  were asked by hand (`research/2026-12-05-tours-of-the-desk-and-the-handheld.md`). Google Benchmark records the
  machine's state in its context and warns, and runs
  ([reducing variance](https://github.com/google/benchmark/blob/main/docs/reducing_variance.md)). Refused: a measured
  run that fails in a remote session, on a cause not proven and a machine reached only so; the driver handing the
  session to the console (`tscon`), which disconnects whoever is at it.
- **A content's known findings fail no tour** (`files/rtx/expected/`), by the user's decision, as web-platform-tests'
  expectation files. Refused: every refusal a fault, under which no mod list's tour could pass.
- **The harness digests a mesh only where the host asks for digests** (`MeshTable::keepDigests`). Refused: a digest of
  every mesh the game adds; the device's buffers read back.
- **The hold is held to its own clock, and the zone around it is read and not asserted** (`queue-held`): Vulkan lets a
  timestamp be written "at any stage that is logically later"
  ([Timestamp Queries](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps)). Refused, by the
  user's decision: the zone held to the time asked; a fixed allowance (`research/2026-12-01-hold-zone-clocks.md`).
- **A table is tested through the contract of what owns it**, and a wait is told from none by a delay
  (`Testing::HeldSubmit`). Refused: friends of the tables, which test what a refactor breaks; a latch in place of
  the delay, under which a call that never waited passes.
- **Every waiting loop of a test has a bound** (`Testing::WaitBound`), past which it fails naming what it waited for.
- **A test that stands inside a wait opens its hold after a delay** (`Testing::HeldSubmit::releaseAfter`): nothing says
  a thread has entered the device's wait, so the time is what tells a call that waited from one that never did. Refused:
  a latch counted down ahead of the wait, under which both return to a submit that has run.
- **Qt's painting pool is off under ThreadSanitizer**, since Qt is built without the sanitizer. Refused: a suppressions
  file, which hides a race rather than the pool.

## Where to look

| to know                                   | open                                                                 |
|-------------------------------------------|----------------------------------------------------------------------|
| what the game asks of a renderer          | `apps/openmw/mwrender/renderer.hpp`, `sceneframe.hpp`                |
| how the ray tracer answers it             | `apps/openmw/mwrender/rtx/rtxrenderer.hpp`, `worldmirror.hpp`        |
| what the scene is                         | `components/rtx/scene/scenedesc.hpp`                                 |
| the walk and the hand-over                | `components/rtx/mirror/sceneextractor.hpp`, `components/rtx/renderer/sceneuploader.hpp` |
| the cells past the active grid            | `components/rtx/mirror/cells/cellstreamer.hpp`                       |
| what stands on the device                 | `components/rtx/renderer/residency.hpp`, `components/rtx/common/slotledger.hpp` |
| what is computed from content, and kept   | `components/rtx/preprocess/contentpreprocessor.hpp`, `components/contentstore/store.hpp` |
| the caches' budget                        | `components/resource/cachebudget.hpp`                                |
| the sky, the air and the sea              | `components/rtx/world/frameworld.hpp`                                |
| the surface model                         | `components/rtx/shaders/brdf.h`                                      |
| what a frame is on the device             | `components/rtx/shaders/visibility.h`, `scene.h`                     |
| the backend's frame                       | `components/rtxvulkan/vulkanrenderer.hpp`, `trace/tracechain.hpp`, `trace/stage.hpp` |
| the light transport                       | `components/rtxvulkan/shaders/trace/`, `shaders/lib/`                |
| the denoiser and the upscaler             | `components/rtx/frame/reconstruction.hpp`, `components/rtxvulkan/upscale/upscaler.hpp` |
| the GUI                                   | `components/myguirtx/rendermanager.hpp`, `components/rtx/renderer/guirenderer.hpp` |
| the two hosts                             | `apps/openmw/mwrender/rtx/rtxrun.hpp`, `apps/rtxtool/session.hpp`    |
