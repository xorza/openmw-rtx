# The ray tracing renderer

How the ray tracer fits into OpenMW: its parts, who owns whom, the order a frame is made in, and the decisions behind
them. A decision is one bullet: the choice, what was refused and why, and its source; *(user)* marks one the user made.
The headers hold the detail and `docs/research/` the measurements. The tree's own words (walk, stand, hand over, hold,
slot, run, ring, epoch) are in [`components/rtx/GLOSSARY.md`](../components/rtx/GLOSSARY.md).

## What the fork is

Upstream OpenMW stays the host engine: cells, references, physics, scripts, animation, weather, GUI logic. The ray
tracer draws the whole picture. Both renderers stand behind one interface in one binary, and the game starts the ray
tracer alone; the OpenGL renderer stays built so that upstream's code merges as it stands, changed only by what
`.notes/UPSTREAM.md` lists. The player's settings are in [`settings.md`](settings.md), the build in
[`build.md`](build.md).

The target is NVIDIA Turing and AMD RDNA 2 and later, through Vulkan's ray tracing. The light is filtered by the
renderer's own denoiser under AMD's FSR, or by NVIDIA DLSS Ray Reconstruction. A PBR replacer's companion maps reach the
trace, and a vanilla scene draws the same whether or not the renderer can read them.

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

The game's library, `openmw-lib`, holds the seam and names no renderer behind it. The ray tracer's game side stands over
it as `openmw-rtx-game`, and each program links the two and hands the engine its host, which makes the renderer:
`PlayedHost` in the game, `Session` in the harness.

A Vulkan fact in `components/rtx` or `apps/openmw` is a bug: the backend keeps Vulkan's headers to itself, so a file that
names one fails to compile on Windows, which has none of its own. The loader is opened at the first instance, so the
game starts on a machine without one and says what is missing. Two places create a backend: `RtxRenderer` and the
harness. OpenSceneGraph stays the content loader whatever draws.

## The build

- **A shader's arithmetic is the build's**: every float operation Vulkan leaves open is pinned and nothing is fused
  (`spirv/spirvpin.hpp`), so every compile of a module computes the same frame
  (`research/2026-10-22-pinned-arithmetic-cost.md`). The structures both languages read are headers that compile as C++
  and GLSL.
- **The game's shaders are compiled into it** as word arrays, as ANGLE's are. Refused: `#embed`, which MSVC lacks; an
  assembler's `.incbin`, a second route.
- **What a start would compute from no content is made by the build**, each table held to its maker by a test, and by
  one program, a verb a step (`openmw-rtx-build`).

- **A library a folder, each naming its direct dependencies** *(user)*, and one statement of the graph
  (`cmake/RtxLibraries.cmake`), as GN and Bazel hold a target to what it names ([`gn
  check`](https://chromium.googlesource.com/chromium/src.git/+/47.0.2493.2/docs/gn_check.md)). Refused: a linear chain,
  which grants every layer all that precede it; a library a subsystem, which leaves the folders inside it to a test
  alone.
- **Three checks hold the graph, each seeing what the others cannot**: CMake refuses a cycle of targets,
  `RtxSourceTreeTest` an include from a library not named, `omw build` a symbol only such a library defines. Refused:
  lld's [`--warn-backrefs`](https://lld.llvm.org/ELF/warn_backrefs.html), which misses a call whose archive the program
  already pulled in; Clang's `-fmodules-decluse`, which says nothing under MSVC.
- **What reads the game's headers is linked as objects, a folder a library still**: the game's own library is one of
  objects, and an archive over it would leave its calls down to the link's order. `run/`, what a run is made with, reads
  none of them, so the harness's libraries and `components-tests` link it with no engine.
- **The played game is a host too** *(user)* (`PlayedHost`), so the engine always has one and names no renderer.
  Refused: the engine making the ray tracer, which holds the game and the renderer in one library; the host in the
  engine's constructor, which changes one more line of upstream's for what an assert in `go` holds.
- **`openmw-components` stands above the settings' vocabulary** (`rtx/options`, `rtx/shaders`), which it stores as the
  ray tracer's own types, and below the rest of the core. `contentstore` and `platform` stay in it: neither closes a
  cycle, and a library below it would take the log and the path conversions out of upstream's for no edge cut.
- **What plans a texture off its header stands with the passes that make it** (`preprocess/texture/filechain`), below
  residency, which plans by it, and the feed, which makes by it. Refused: a shape asked of `TextureFeed`, a virtual call
  for a pure function.

## The seam: `MWRender::Renderer`

The one interface the game talks to; read its header first. The game describes each frame as a `SceneFrame` in the
content's own numbers, and pictures away from the eye (the local map, the doll, the world map) are seam types too.

- **Nothing below the seam is abstracted**: contexts, swapchains and acceleration structures belong to one renderer. A
  pure virtual is a question both renderers answer, a default body an empty answer one has no work for.
- **The ray tracer is the one renderer started**: any failure ends the start in the fatal error box.
- **One presentation** (`Misc::Presentation`): each renderer draws at `[Video] resolution` and shows it scaled into the
  window; the GUI, the projection, the pointer and Lua read the frame from it.
- **A request answers its own refusal**: the call does the work or says why not; modes and settings keep
  `RenderSupport`'s declaration, which the settings window and the launcher read.
- **The frames are paced by `FramePacer`, which the renderer holds.** Refused: the engine owning it, which threads it
  through three of upstream's classes.
- **Who rings the water is decided above the seam and carried by the frame** *(user)* (`WaterWakes`,
  `SceneFrame::mRings`). Refused: a seam call for an actor that changed cells, which left the ray tracer asking the
  world inside its frame beside the Lua worker.
- **A seam call that may not fail is `noexcept`** (Core Guidelines E.12). Refused: a throw into `Engine::frame`'s catch,
  which repeats the cell change over a renderer stopped mid-frame.

## The game-side owner

`apps/openmw/mwrender/rtx/`. `RtxRenderer` drives each frame itself, with no viewer and no cull, through a phase state
machine every entry point asserts. `WorldMirror` mirrors the scene graph into the core's scene and runs the cell ring;
`SkyReader` turns the game's sky into the core's `WorldReading`; `ViewQueue` makes the pictures in the interface.
Its folders are `run/` (what a run is made with and reports), `world/` (the mirror and the sky), `content/`, `view/`
and `frame/` (a frame's own bookkeeping).

- **Two hosts, one renderer**: a played session and a harness run reach it through one record (`RtxSetup`), the host
  answering per frame what to sample, keep and report. The settings are derived once (`RtxSettings::derive`); the core
  reads none.
- **Settings apply at the next frame** (`FrameSettings`), so a rebuild that fails is reported there. Refused: a
  rebuild inside the settings window's call, whose failure ended the process.
- **`Residency` and `ContentPipeline` are the renderer's own members.** Refused: an owner over the two, which would hand
  both out again, as the mirror, the pictures and the loading screen each need one.
- **The harness is handed the backend whole** (`FrameContext`): it takes the frames still in the ring and the pixels of
  both pictures, calls that change it. Refused: a `const` reference, cast or widened at once.
- **A view writes itself in a register that calls no view** (`ViewRegister`), and the queue over it makes the calls.
  Refused: an interface each for a view and an overlay, two virtual types with one implementation each.
- **Jumps are told by stable identity** (`SceneUtil::StableIdentity`). Refused: the node's address, which a new node can
  reuse.

## Loading

What the game reads from files (`components/resource`), changed for the handheld's memory and the preloader's re-reads
(`research/2026-11-15-content-reads-and-host-memory.md`) and kept in the fork *(user)*.

### The caches' budget

- **What is read from files is kept by a byte budget, least recently used first** (`Resource::CacheBudget`), across
  every cache; an entry anything holds stays. Refused: a longer expiry, still unbounded; a fixed share a cache, wrong
  for some content. What the game builds from memory keeps upstream's timer.
- **The budget is derived every second**, by one sampler of the system's memory (`Resource::MemoryArbiter`) that also
  bounds the device's on a unified device, with no setting.
- **What the system leaves the process is less what of the process is in swap** (`Platform::availableMemory`): a budget
  read off `MemAvailable` alone grew by what it pushed out.
- **The heap's free memory is the caches' room, and an evicted value dies off the lock and off the frame**
  (`Platform::heapHeld`, `research/2026-11-18-device-memory-as-the-system-counts-it.md`). Between two reads it is
  carried by the caches' own flows *(user)*, since a read holds every allocating thread
  (`research/2026-11-20-heap-report-read-time.md`). Refused: a trim on a timer.
- **A read of the system's memory that failed is not a system that states none** (`Platform::MemoryUnread`): the last
  figure stands.
- **No insertion waits on an eviction's destructors.** Refused: one mutex over the look, the eviction and the
  destruction, which a miss on the frame's thread waited out.
- **A cgroup's pages of files are room, active and inactive both**, as the kernel's `MemAvailable` counts them ([cgroup
  v2](https://docs.kernel.org/admin-guide/cgroup-v2.html)). Refused: `inactive_file` alone, which states what a
  container uses and not what it may take.
- **A large buffer never reaches an arena, and the arenas are four** (`Platform::tuneHeap`), so a large block is given
  back whole whichever thread frees it (`research/2026-11-17-handheld-allocator-tunables.md`). Refused: a second
  allocator.
- **One load a key in flight** (`BudgetedObjectCache::getOrLoad`), as Go's `singleflight`.
- **An archive is opened once and read by position** (`Platform::File::readAt`). Refused: a memory map, whose pages
  count against a handheld's memory.
- **A stream reads a request past its buffer straight into the caller's memory**, as libstdc++'s `basic_filebuf` does
  (`research/2026-12-01-model-reads.md`).
- **The navigator's tiles stand under the one budget and yield first** (`NavMeshTilesCache`, `Resource::EvictionTurn`),
  being a read away in the tile store (`research/2026-12-03-navigator-tiles-and-the-budget.md`). Refused: a cap of their
  own; one order by use with the models.
- **A kept tile is filed under the tile store's key**. Refused: upstream's key, a copy of the recast mesh and over half
  of what a tile kept.
- **A preload is a guess, skipped past the budget** (`CellPreloader`) and asked again later. Refused: waiting for room,
  which stalls the queue.

### What an entry counts

The counting rules are the user's (`research/2026-12-04-repack-heap-by-owner.md`).

- **An entry's bytes are what it takes of the heap** (`resource/entrybytes.hpp`), each block as the allocator gave it,
  as Firefox's memory reporters ask; shared bytes are stated in the one cache that owns them. Refused: allocations
  counted around a load, which replaces the binary's `operator new`.
- **An object of an entry states what it holds past its own block** (`Resource::HeldBytes`), and what two objects share
  is stated once (`Resource::SeenBlocks`). Refused: a table of the record types that hold keys, which misses a type
  until it learns it.
- **A tree is counted a node a value, by what its library asks of the allocator** (`Resource::treeNodeBytes`).
- **Left out**: the lists a template's nodes and drawables keep of each other, under a hundredth of it, and what
  `std::make_shared` made, whose block no system states from a pointer into it.
- **A skinned or a morphed drawable makes the geometries it poses into at its first cull** (`SceneUtil::RigGeometry`,
  `MorphGeometry`): a template, which nothing culls, copied its source twice for nothing.
- **OpenSceneGraph is told of one graphics context**, since every drawable, buffer object and texture keeps a list a
  context, 32 long unless told.

### Textures and models from files

- **A model holds a texture's header, not its texels** (`Resource::ImageHeader`): texels are read when wanted and let go
  once the device has its copy (`research/2026-11-16-texture-uploads-and-host-memory.md`). Refused: freeing a shared
  image's texels in place, which every reader would race.
- **A file is keyed once, where its texels are first read** (`Rtx::ImageDerivation`, `Rtx::FileKeys`): the header
  carries the file's key and every fact a material asks. Refused: a key hashed, or facts read, at each ask.
- **A model's geometry carries its fold from where the model is loaded** (`Rtx::ModelDerivation`), as Unreal's derived
  data rides its asset. Refused: the store's memory holding every shape for the frame.
- **A file whose stamp stands is a header with no read of it** (`Rtx::SourceIndex`), as Git's index answers a file whose
  stat stands; a record is filed only of a file settled two seconds ([racy-git](https://git-scm.com/docs/racy-git)).
- **A stamp is a file's size and both its times** *(user)*. Refused: the size and the modification time alone, which a
  copy restores.
- **The source index and the manifest are one mechanism, and written as the session goes** (`Rtx::StampedRecords`),
  whole, by whichever thread files the first record after the interval
  (`research/2026-12-06-the-source-index-held-and-laid.md`). Refused: a write at the owner's end alone, which a crash
  never reached; a journal, a second format; laying on the store's thread, a callable that outlives the index it reads.
- **A size the content states is checked where it enters and failed as content is** (`FeedFailed`), and texels read
  through a header are held to it there. Refused: asserts past the read, on data the world supplies.
- **A chain the system's memory has no room to make defers its request, and a failure is the file's** (`FeedDeferred`):
  it is asked again after a wait that doubles. A change of cells does not wait for it and a picture kept does *(user)*,
  since a tile painted with a stand-in is kept in the save. Refused: failing the row for good; a wall clock, which a
  repeated run does not share.
- **A chain holds sixteen levels at the most** (`sChainLevelsMost`), and a longer side is refused where it is described.
- **A lease gives its place back** (`LeasedPool`). Refused: a take and a give around the work, which a throw between
  them left counted for good.

### Residency

What of the content stands on the device, decided in the core (`Rtx::Residency`) and carried out by the backend.

- **Residency plans every texture, and the device stands what it is told** *(user)* (`ResidencyDevice`): a texture rises
  to its want and comes down for the arena's cap, as Unreal's streamer does (`research/2026-11-20-memory-prices.md`).
  Refused: the backend choosing levels as its pools allowed, which refused for good at a full pool.
- **One residency policy for the content** *(user)*: textures and static meshes follow the plan, and content nothing
  names rests while it fits. No more of a table's rows rest than are held (`SceneDesc::boundResting`,
  `research/2026-11-20-handheld-rooms-resting.md`). Refused: a limit a kind; a byte limit beside the cap.
- **A raise and a lowering are held apart by two watermarks** *(user)* (`Rtx::ResidencyPlan`), as the kernel's reclaim
  is.
- **A want that fell lowers nothing while there is room** *(user)* (`ResidencyPlan::keepCache`), as Unreal and Unity
  keep such levels (`research/2026-12-04-textures-raised-again.md`). Refused: a level lowered with room to spare, which
  came back as a read and an upload.
- **A texture stands from the level its nearest user asks** *(user)*: no finer than the primary ray's cone resolves at
  that distance. A want that rises is taken at once, one that falls after half a second (`Residency::sWantHold`); a
  texture nothing asks has no want, which is not a want of level 0. Refused: a scan of the placements each frame; a
  feedback pass, which measures what a derived bound states.
- **A texture slot is room the content never reaches, and not a budget** *(user)* (`TEXTURE_SLOTS`,
  `research/2026-11-24-texture-slots-by-reach.md`).
- **A lack belongs to the hand-over of one scene** (`SceneLack`), and a picture waits on its own scene's alone: a
  covered world waited on what the inventory doll lacked.
- **A sprite's light bake is planned as one with its source**. Refused: planned after it, which starved the bake.
- **Texels come from a feed, taken in the order asked** (`TextureFeed`, `TextureHands`), so two processes stand one
  image on one frame. Refused: a table the uploader polled, in the order the threads finished.
- **A made chain is handed over in a buffer of a bounded pool, read a segment at a time** (`Rtx::BufferPool`), as
  DirectStorage reads into a bounded staging buffer. Refused: a buffer allocated a read; reading into the staging
  memory, which is write-combined.
- **A request is admitted with the room its texels take** *(user)* (`TextureHands::ask`, `BufferPool::reserve`): no
  thread waits on the pool, and a request with no room is asked again first (GitHub #77). Refused: the front request let
  past the pool's most.
- **Residency walks every row a hand-over, and not the rows that moved** (`research/2026-12-01-room-after-the-land.md`).
  Refused: lists kept by change, for a walk that costs next to nothing.
- **On a unified device the host's caches and the device's rest compete** *(user)*: the host's yield to the device's
  memory, and content resting on the device keeps no host copy. Refused: a fixed split.

## The interface

MyGUI draws the whole interface, as upstream; only its backend changes. `MyGUIPlatform::GuiRenderManager` is the seam,
implemented by upstream's OSG manager and by `MyGUIRtx::RenderManager` over `Rtx::GuiRenderer`. A picture inside the
interface is traced from a scene of its own, with no history.

- **The interface is drawn in the present's submit, and in one of its own where the present takes no image**
  (`GuiDrawer::present`), as a minimised window's does (GitHub #94). Refused: no interface on an unshown frame, which
  leaves a screenshot without it.
- **The frame a loading screen holds up is written through its texture's own lock, and the interface owns the texture**
  (`FrameReader::freeze`). Refused: an image under a shared texture, which stood in main memory for the session; a
  handle the renderer keeps, which outlived the interface.

### HDR

- **A picture over white is held in SDR's own display values, carried on past one** (`PictureRange::Hdr`), and is
  written as PQ once, after the interface (`HdrEncodePass`). A menu then blends as it does in SDR and stands at the
  desktop's white. Refused: the frame made in PQ, where the interface's edges and glass blend wrong and every pass would
  know of nits; scRGB, which NVIDIA's Linux driver does not offer.
- **SDR is HDR at a headroom of one**: one curve whose end is the display's peak over white (`toneMap`), so what stands
  under the compression is one picture on both, and SDR's is what it was to the bit. Refused: a curve of HDR's own.
- **White is the system's**: its SDR white in nits on Windows, and 203 on Wayland, whose compositor scales the picture
  to where the player's slider puts it ([KWin's scaling](https://bugs.kde.org/show_bug.cgi?id=494134)). Refused: a paper
  white and a peak of the game's own, which repeat the system's settings and disagree with them.
- **The display is the one the window stands on, asked each settled frame** (`Presenter::followDisplay`), so a window
  moved, a slider and the system's switch are followed as the game's own box is. On Windows SDL 3.4 answers for neither a
  move to another display nor the slider, which it does from
  [c0044f8b19](https://github.com/libsdl-org/SDL/commit/c0044f8b1987edfab54eb7ae97f27e8168a5732d) on; a patch of it was
  refused, so the game is started again there. Refused: the first display that has HDR, read at the start.
- **What leaves the device as a picture is SDR**: a screenshot, a save's thumbnail and a frozen frame are brought the
  rest of the way under white in closed form (`sdrHeadroomOf`). A measured run is SDR unless `--hdr` asks, whatever the
  shipped setting says.

### A live scale and font size

`[GUI] scaling factor` and `[GUI] font size` apply while the game runs (`research/2026-10-31-mygui-font-lifetimes.md`,
`research/2026-10-31-mygui-list-line-height.md`).

- **Derived, not cached**: the fit is computed at every layout and compared with the last. Refused: one raster for the
  largest scale, always paid; a restart.
- **One owner, one call** (`Gui::InterfaceFonts::fit`), and **a font is rebuilt in place**. Refused: loading the fonts
  again by name, which leaves every text holding a deleted font.
- **Every font user is known by construction**: texts and lists stand in MyGUI's factories and enter a registry.
  Refused: a walk of the widget tree, which misses skin children and popups.
- **A window that keeps sized rows lays them out again** (`WindowBase::refitText`). Refused: rebuilding the whole
  interface, which loses every window's and Lua element's state.

## The core

`components/rtx/`. What is true of Morrowind's content, of light transport and of what the scene is, written once for
every backend. A folder is a library and names the libraries it includes from in its `CMakeLists.txt`, a folder
inside another one of its own.

| folder              | holds                                                                   |
|---------------------|-------------------------------------------------------------------------|
| `shaders/`          | the structures core C++ and GLSL both read                               |
| `common/`           | what knows no scene: contracts, results, rows, the clock                 |
| `options/`          | what the settings name of the ray tracer: its choices and their spellings |
| `containers/`       | slots, runs, pools and maps                                              |
| `threads/`          | jobs, and what is shared among threads                                   |
| `image/`            | a texture file read: its formats, texels, alpha, levels and painted light |
| `scene/`            | `SceneDesc`, its rows and tables, and what makes textures of it          |
| `preprocess/`       | `ContentPreprocessor`, its keys, cache and costs, and its passes         |
| `residency/`        | what of the scene stands on the device, and at which level               |
| `frame/`            | what a frame is asked for and sampled with: the camera, the reconstruction |
| `world/`            | the sky, the air and the water a frame is told, and the sea's waves      |
| `renderer/`         | `Rtx::Renderer` and what it hands, reports and writes                    |
| `mirror/`           | the walk from the scene graph, how it reads a surface and a lamp, and the cell ring |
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
  renumbered. `Rtx::SceneExtractor` mirrors an OSG subtree into it, its identity maps living across walks, so a still
  frame costs what moved.
- **The scene's space begins at the corner of the cell grid nearest the eye** *(user)* (`Rtx::SceneOrigin::nearest`,
  GitHub
  #98), so a float steps finely around the eye on any content (`research/2026-12-05-a-far-land-on-a-float-grid.md`). It is a
  function of the frame's eye alone, so a place's picture is the place's. Refused: the eye itself, as Unity's HDRP and
  Unreal, which moves every top-level instance on every frame the eye does; doubles made of two floats, which a
  top-level structure cannot take.
- **A place in the world is a double wherever it is computed, moved or handed on**, upstream's physics and its scene
  node included (`.notes/UPSTREAM.md`, "Faults fixed"); a float holds one only in the format's record, and about the
  frame's corner on the device. Refused: the hand-over from the physics alone, which left a step's advance rounded to
  the grid.
- **A reference owns its place** (`MWWorld::RefData::getWorldPosition`), as large worlds in Unreal and Godot keep every
  transform in doubles, and its record's floats are narrowed from it. Refused: every reader retyped to the place; the
  scene node read back, which a reference out of the scene has none of.
- **A world position is `Misc::WorldPosition`, a point and no vector**, as `std::chrono::time_point` stands beside
  `duration`: nothing narrows it but a call that says so (`SceneOrigin::about`, `narrowed`), where an `osg::Vec3d`
  becomes a `Vec3f` with no warning. Refused: `Misc::StrongTypedef`, which converts back; the movement solver's own
  arithmetic, rewritten against every merge; a second type for a place about a scene's origin, which is every float the
  device takes.
- **A row is laid about the corner nearest its own place** (`InstanceRecord::mAbout`), as Unreal's tile and offset, and
  the device takes the frame's corner off it (`toplevelpack.comp`), so a frame about another corner writes no row.
  Refused: every row about the frame's corner, a hitch where the corner moved.
- **What outlives a frame keeps its place in the world** (`Rtx::WorldTransform`). Refused: rows carried by the
  difference at a change, which round twice, so two runs would draw two pictures.
- **A change of origin resets no history** (`FrameBefore::mEyeMotion`, `LampChanges`), and what is laid over the world,
  as the fog's field and the sea's tiles, is handed where the origin lies on it.
- **What the trace draws by is a placement's key, never its slot** (`MeshInstance::mKey`), as Cycles keys an object's
  random number by its name: slots follow the ring's thread, and two runs drew two pictures. Refused: the transform,
  which moves with an actor.
- **A vertex's normal and colour are packed for the device once** *(user)*: an octahedral normal with a "present" bit,
  the colour in half floats. Refused: `SNORM` normals with no "none"; `UNORM` colours that clamp.
- **The tables a world fills and empties cell by cell are steady maps** (`Rtx::SteadyMap`), never rehashed on a frame.
  Refused: Boost's open-addressing maps, which rehash a table short of its room; a node map, an allocation an insert; a
  dependency for it *(user)*.
- **A mesh's runs stand where they were placed** (`RunAllocator`). Refused: compacting, which moves live geometry and
  every device address built from it.
- **`Rtx::ContentPreprocessor` is the one way anything is computed from the content**: every pass states everything it
  reads, which is the key its output is filed under in the content store.
- **A rule is a type of values in and values out, and what needs a device, a world or a thread calls it**, Bernhardt's
  functional core ([Boundaries](https://www.destroyallsoftware.com/talks/boundaries)), so each case is a row of a test.
  Refused: test doubles of the device or the world, which test the double.
- **A field list several walks need is one `constexpr` table of member pointers beside the fields**, until reflection
  writes it. Refused: an X-macro; the list restated in each walk.
- **A chain's holders are the reference count its rule reads** (`ChainKeys`). Refused: counts kept by hand, which a
  missed hold splits silently.

### The cell ring

`mirror/cells/` stands the world past the loaded cells, which rays reach: the ground, the statics as instances of their
templates, the lamps. A reader thread prepares cells and the frame adopts them.

- **The ring's files stand by the thread that owns them, in the order they include each other**: `templates/`, what any
  thread reads of a model; `cells/read/`, the reader's; `cells/supply/`, the hand-over; `cells/`, the frame's. Refused:
  one flat folder, whose parts included each other.
- **One table between the frame and the cell reader, a record a cell** (`Rtx::CellTable`), each read a stage under one
  monitor; the thread is `CellSupply`'s and the policy `CellStreamer`'s. Refused: request lists kept in step by hand.
- **The ring adopts one cell a frame, and a flight faster than that keeps up with leaves the far rim behind**, counted
  (`AdoptionBacklog`, `research/2026-12-01-ring-adoption-at-speed.md`). Refused: a second cell on a frame that is
  behind, the batch behind a threshold.
- **The reader runs at most `CellTable::sReadAheadMost` reads ahead of the frame**, and lends cells and models and
  nothing else.
- **No read waits outside a band, and a settled walk waits for the nearest read any band lacks** *(user)*
  (`CellTable::retarget`, `findOwed`), so the cell a settled frame adopts never follows the reader's clock
  (`research/2026-12-06-a-settled-walk-waits-for-every-band.md`).
- **What the frame gives back is appended into room the reader made when it lent it** (`CellReturns::makeRoom`), so a
  publish allocates nothing under the lock.
- **The world is whole before a frame shows it** (`Renderer::standWhole`), at a door, a load and a crossing alike: what
  the game stands for itself is waited for under covered frames, and the rest streams in behind. Refused: holding the
  whole reach; holding nothing, which drew the player's own cell in stand-ins; a timed hold.
- **What the game preloads is asked ahead** *(user)* (`MaterialsAhead`): the preloader tells the renderer each model it
  loaded, whose textures stand hidden at their floor
  (`research/2026-12-02-crossing-holds-for-what-the-game-inserts.md`). Refused: the textures known first as the game
  inserts a cell's objects, which held the handheld's frame; the cell reader resolving those objects, the game's rule
  written twice.
- **A flipbook's every frame stands with its material** (`MaterialTable::setFrames`), at a slot and a file a frame
  (`research/2026-12-04-flipbook-frames-arrive-as-shown.md`,
  `research/2026-12-04-glow-sheets-and-flipbooks-at-rest.md`). Refused: each frame met as the flipbook turns to it,
  which drew the stand-in; the last frame held until the next stands.
- **What is counted as missing or coarse is what is shown** (`isShown`). Refused: every demanded tier counted, under
  which a crossing waited for what no frame shows (`research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **Ahead by upstream's predictions, hidden until in reach** (`Rtx::PredictedBands`), and a target keeps the two centres
  nearest the eye *(user)* (`CellTarget::sCentresMost`).
- **The bands follow the eye once it moved an eighth of a cell over the ground** (`CellStreamer::sFollowShare`,
  `research/2026-12-01-ring-retarget.md`).
- **A cell's ground is held `Shown` inside the drawn reach, `Hidden` in a band past it and `Kept` past every band, and
  indoors the land rests.** Refused: the ring's whole hold live beside a room nothing of it is drawn in.
- **The ring is collected inside the world's walk, the walk told its frame at the call** (`WalkTold`,
  `SceneExtractor::WorldWalk`), and the mirror's owner calls both, so the walk names no ring. Refused: an interface for
  the walk's guest, a second virtual type for one caller; setters entered and left around the call, whose forgotten reset was a later walk's fault.
- **A billboard the ring stands turns to the walk's eye on every walk** (`Rtx::facingEye`). Refused: the rotation its
  file was authored with, which snapped round when its cell loaded.
- **A reference the game moves to no finite place is held away and refused once.** Refused: the assert, on a place a
  script or a save supplies.
- **A held cell keeps one row a reference** (`HeldReference`), and **a placement keeps its transform** *(user)*,
  composed once where its cell is adopted (`research/2026-12-06-composing-a-placement-at-the-stand.md`). Refused: a copy
  of the row on every placement of every part; composing at the stand.
- **Refused in the ring, each measured first** (`research/2026-12-01-ring-retarget.md`): a held row's trim; cells let go
  a few a frame; a model's packed streams given back once adopted; rooms sized from the reach; a cache of what no cell
  holds.

### The world a frame is told

`world/`: a `WorldReading` becomes the frame's sun, moons, sky, clouds, fog and water.

- **A weather's air is measured over its record's share of the reach** *(user)* (`distantFogRamp`, GitHub #89), as MGE
  XE scales a distant fog, and runs as far as the world is built *(user)*. Refused: the record's depth over the whole
  reach, an ash storm let through; the ring drawn in with the weather (`research/2026-12-02-a-storms-air.md`).
- **A lamp with no body is not seen in the air** *(user)* (`Shaders::lightSeenInAir`, GitHub #92), as Unreal takes a
  fill light out of its volumetric fog: it still lights surfaces and what stands in the air. Refused: such a lamp out of
  the air's field whole, which darkened a cave's crystal; every lamp out of the air
  (`research/2026-12-04-lamps-with-no-body-in-the-air.md`).
- **A Light spell's shadows open to its bearer's size** *(user)* (`Rtx::makeSpellLight`, GitHub #117): its falloff keeps
  the source its radius asks for. Refused: one smaller source for both, far too bright at the bearer's feet.
- **A lamp's shadows open to what glows in its model** *(user)* (`SceneUtil::glowRadiusOf`), and never wider than its
  record's radius allows. Refused: one cap for every lamp, which sharpens a brazier to a lantern's edge.
- **A night's cloud deck carries the content's own paint over its light** *(user)* (`Rtx::nightCloudGlow`, GitHub #118).
  Refused: a deck that passes more light, which changes the day and shows no shape without a moon.
- **A constellation or a nebula lies by its mesh's texture coordinates** (`Rtx::readNightSky`), on one of two planes.
  Refused: the mesh's triangles on the device, for sheets these fit closely.

### Materials

- **The surface is glTF 2.0's metal-roughness** (`shaders/brdf.h`); a vanilla surface is that model with no specular
  reflectance.
- **A vanilla colour reaches the trace as it was painted** *(user)*, as RTX Remix draws it. Refused: dividing out an
  estimate of the painted light, which took out the grime with it.
- **A model's vertex colour tints by its hue and a share of its brightness** *(user)* (`VERTEX_COLOUR_SHARE`), as RTX
  Remix's `rtx.vertexColorStrength`. Refused: the hue alone, which drops the grime; the colour whole, which darkens a
  corner twice.
- **A blend is a pane where a cut misstates much of its texture** *(user)*: otherwise a mask cut at a half (GitHub #80).
  Refused: a texture reaching solid anywhere as a mask; every texel of a mask met by its alpha, whose noise the user
  refused; a list of textures (`research/2026-11-30-blend-mask-statistics.md`).
- **A layer that lies on the solid behind it is that solid's paint** *(user)* (`liesOn`), as RTX Remix blends a decal
  onto its surface. Refused: every layer lit by a bounce of its own (`research/2026-11-30-panes-and-paint-bench.md`).
- **A mapped normal's light fades by GGX's shadowing**, as Cycles (Conty Estevez et al. 2019). Refused: Chiang et al.
  2019, flat patches at a grazing sun (`research/2026-11-07-bump-terminator.md`).
- **The normals the content smoothed across a hard edge are split, each face taken as it is wound** (`CreaseSplit`,
  GitHub
  #83). Refused: a face turned to the side its authored normal stood on, which lit Vivec's entrances from behind.
- **A shadow ray leaves from the surface the vertex normals describe only toward the facet's terminator**, as Cycles
  weighs Hanika's offset. Refused: the lift on every ray, which took the sun past a ledge
  (`research/2026-11-19-shadow-lift-leak.md`).
- **A `_spec` map's blue is an occlusion on indirect light alone**, as Filament and Unity's HDRP read one. Refused: in
  the albedo, which darkens the sun (`research/2026-11-07-specular-map-blue-channel.md`,
  `research/2026-11-28-specular-occlusion.md`).
- **One specular layout, a classic map converted** *(user)*, as Khronos converts specular-glossiness. Refused: the
  layout as a setting; every map read as metal-roughness.
- **An `_nh` map's relief is marched, as RTX Remix marches it** (Tatarchuk 2006), once by the trace and read back by
  every later stage. Refused: a max-mip quadtree; true displacement
  (`research/2026-11-08-parallax-occlusion-techniques.md`, `research/2026-11-08-relief-cost-and-noise.md`).
- **A relief is marched in the frame of the sheet its texture is laid on** (`ReliefFrame`). Refused: the mesh's
  tangents, whose relief swam under a temporal upscaler (`research/2026-11-21-relief-frame-swim.md`).
- **A mod's detail, decal, bump and gloss maps are read as `objects.frag` reads them**, behind a material's bit
  (`MATERIAL_MOD_MAPS`, `research/2026-11-15-mod-maps-registers.md`).
- **A back face's normal is turned round, and groundcover's mirrored through the card** (`MATERIAL_GROUNDCOVER`).
  Refused: mirroring every surface's, which facets a smooth surface seen from its back.

### Content the renderer cannot use

Never an assert and never the end of a frame: readers answer with a `Result`, every refusal is reported once to
`Rtx::Refusals`, a refused texture draws as a stand-in, and anything else refused is left out.

- **State is read by what it does, not by its presence**: only a stencil test that can reject is unread.
- **An image file is read where upstream's reader reads it, and nowhere else** *(user)*. Refused: a reader of the fork's
  own, for content upstream cannot show.
- **Faces a wireframe draws are lines, left out as an `NiLines` is** *(user)*.

### Reconstruction

- **`RenderProfile` is what a run decides once, and `Reconstruction::resolve` the one rule** for who filters the light,
  the jitter, the noise source and the texture level bias.
- **Who filters the light follows what the upscaler takes**, a capability and never a vendor
  (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`).

### The content store

What the preprocessor makes of the content is kept across sessions in `ContentStore::Store`, filled on the loading
screen.

- **The store is the game's input**: every form the renderer reads of a file is made on the loading screen and read in
  play; the game computes only a miss, through the same pass. The scene graph stays the renderer's one input.
- **The store is filled on the loading screen, in the game's own process** *(user)* (`Rtx::ContentPreparation`).
  Refused: a child tool behind a pipe; a launcher tab, a second route.
- **The preparation's memory is dispatched** *(user)*: the largest queued chain that fits the budget goes first and
  smaller ones backfill (EASY, Lifka 1995). Refused: a semaphore, which blocks on its head.
- **A job's keys say what it owes**: a chain not admitted leaves a key the store does not hold, and its job is walked at
  the next start (`PreparationManifest::standingDigest`). Refused: a count of chains unmade beside the keys; a retry
  inside the run, which waits on memory nothing in the run frees.
- **The preparation is incremental by each file's stamp; the lookup is by content** (`ContentStore::Key`: the pass's
  name and version and every byte it reads), as ccache's direct mode: a lying stamp costs a miss, never a wrong answer.
  Refused: a key of path, size and time, which a file inside a BSA makes quietly wrong.
- **A pass's version is held by a test** (`RtxPassVersionsTest`). Refused: the build's revision in every key, which
  empties the store at every build.
- **A texture pass states a version an encoding** (`ChainPass::sVersions`), so a change to what is made of a normal map
  leaves every colour's chain found.
- **One file an entry, and every entry untrusted**, as ccache and Bazel's disk cache: a trailer with a digest, a
  mismatch a miss, a write a rename, and a short file, which an unsynced rename leaves after a power loss
  ([LWN](https://lwn.net/Articles/322823/)), written over. Refused: SQLite *(user)*; a pack file a pass; a sync before
  each rename.
- **An entry's file stands in its kind's version's folder, and what no build kept makes is a folder retired by a
  rename** *(user)* (`Store::start`), as Chromium's disk cache moves a stale cache aside. Refused: a sweep that read
  every entry's trailer, minutes on a player's store (GitHub #95, `research/2026-12-04-content-store-sweep.md`).
- **A change of layout or of a kind's version takes over what it left as it was** (`Store::adopt`): an entry missed is
  looked for under each other kept build's version and linked into this one's
  (`research/2026-12-05-the-last-releases-store-taken-over.md`). A build that changes a payload brings its converter.
  Refused: an upgrade that opens every entry, the sweep again; a copy, which doubles the store; a move alone, which has
  an A/B make the entry twice.
- **The layout's version and an entry's format are two numbers** (`Store::sLayout`, `Store::sEntryFormat`), every format
  back to the oldest known read. Refused: one number, which refused files a layout change did not touch.
- **The store keeps the entries of the last two builds' versions** *(user)*, so an A/B of two trees sweeps nothing. **No
  size cap** *(user)*: an evicted entry is one play computes.
- **The frame asks the store nothing, and the store holds nothing in memory**: what a frame needs rides what it reads.
- **The device's derivations stay at arrival** (the normal spread, the sprite light bake, the ground composite), and no
  acceleration structure is stored, as a driver update invalidates it.
- **A quit asked under the preparation leaves the wait and stops it.** Refused: ending `Engine::go` early, a change to
  upstream's start.

### The navigator

Its tiles, and the updater that makes them. The figures are in `research/2026-12-05-what-moves-under-the-navigator.md`,
`research/2026-12-05-a-crossing-waits-behind-tiles-built-again.md` and
`research/2026-12-05-what-a-wait-for-the-navigator-holds.md`.

- **The navigator's tiles in the content store** *(user)* (`DetourNavigator::NavMeshTileStore`): a tile is keyed by
  everything Recast builds it from, by value (`research/2026-11-10-navmesh-cache.md`). Refused: SQLite; a key of model
  paths and transforms.
- **The navigator's mesh holds an object where it last rested** *(user)* (`TileCachedRecastMeshManager::settle`): an
  object told elsewhere leaves its tiles as they were built, and once it has rested they are built once. Built at each
  moment, a tile under a floating scrap was built several times a second for as long as its cell stood. Refused: out of
  the mesh while it moves, as Unity has it, which is right where agents steer round what moves, and nothing here does; a
  kept heightfield, for the smaller part of a build. The cost: what travels and never rests stays where it last did.
- **A rest is `min update interval` of the world's own time.** Refused: a wall clock, which takes a pause for a rest and
  makes two runs differ; one step untold, which a script on a timer defeats.
- **A tile's mesh is built from what the mesh manager holds**, so a build made for another reason takes no pose in
  mid-motion.
- **A tile that holds what moved is never kept** *(user)* (`RecastMesh::holdsMoved`), as Unreal keeps a baked mesh and
  applies what moves at run time. Refused: a cap on the store, which still writes them
  (`research/2026-12-05-the-navigators-tiles-over-eight-flights.md`).
- **Every other tile is kept, one that changed after it was first made too** *(user)*. Refused: upstream's rule for its
  database: a tile at a cell's edge is changed by the cells arriving beside it at every crossing, and was built from
  nothing each time.
- **A navigator tile with no mesh is kept as one** *(user)* (`DetourNavigator::isEmpty`), and a build that failed is
  not. Refused: writing whatever came back empty, which keeps one failed build for every session after; telling the two
  apart by Recast's error log, which some failed allocations do not write.
- **The game says at the add whether an object stands where the content placed it** *(user)*
  (`DetourNavigator::ObjectPlacement`): a cell entered again adds an object where a script left it, which the navigator
  cannot tell. Refused: a tile's first write held until it has stood a while; every object whose record names a script,
  which misses what another object's script moves.
- **A cell reference says whether its pose and scale are the ones it was made with** *(user)*
  (`MWWorld::CellRef::isPlacedAsMade`), since the game writes over both. Bethesda's later engines keep a flag an aspect
  ([CommonLibSSE](https://github.com/Ryan-rsm-McKenzie/CommonLibSSE/blob/master/include/RE/T/TESObjectREFR.h)). Refused:
  the content's pose kept on every reference; the save's own rule of what changed, which marks a sixth of a new game's
  objects.
- **The running game goes on writing the navigator's tiles** *(user)*. Refused: a store written only by a bake before
  play, which costs every tile of every agent size up front.
- **The navigator's worker serves what a wait stands on first** *(user)* (`SpatialJobQueue::popAbsentCloserThan`), so a
  wait finds its tiles done or next. Refused: the mesh's absent tiles first by the straight line, which is not the
  wait's distance; upstream's draft [!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517), which orders
  nothing until a wait has begun. Measured and not taken: a second worker; the waiting frame running its tiles' jobs
  itself.
- **A navigator job posted while its tile's job is at work is held until that one ends** (`JobQueue::hold`). Refused:
  upstream's queue of it, where the worker found the tile locked and put it off by an interval, idle, with a frame
  waiting.
- **A navigator's mesh is asked whether it holds a tile, and nothing beside it keeps count** *(user)*
  (`Job::mAbsentTile`). Refused: upstream's set of present tiles, kept by hand and missed where a tile was dropped, so
  that waits passed tiles no mesh held; that set mended, as upstream mended it once more
  ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598)), which leaves the copy for the next path to miss.
- **A wait takes the navigator jobs it stands on out of their delay** *(user)* (`JobQueue::flush`), as the kernel's
  `flush_delayed_work` does ([kernel.org](https://docs.kernel.org/core-api/workqueue.html)). Refused: no delay for any
  tile the mesh lacks, which leaves one changed every frame built every frame.
- **A navigator job is of a mesh's tile** *(user)* (`DetourNavigator::MeshTile`). Refused: upstream's key of agent and
  tile, under which a post for an agent's new mesh was dropped behind a queued job of the mesh before; the manager
  cancelling a mesh's jobs, a call every such place must remember.
- **The navigator's delayed jobs are a heap by the time each is due** *(user)* (`JobQueue::mDelayed`), as Java's
  `DelayQueue`. Refused: upstream's order of posting, which left a due job behind one due later; an ordered map, a node
  allocated on the frame thread for every delayed job.

### Texture chains

- **Every normal and data map's chain is rebuilt, and a colour file keeps its own** *(user)*: data maps' shipped chains
  are often wrong below level 0 (`research/2026-11-08-normal-map-chains.md`).
- **The filter is a box of the level above, a normal averaged as a vector**, in linear light for a colour, as Unreal's
  `SimpleAverage`; the spread measured from the finest level (Toksvig).
- **A normal map is whole in BC7, in one encoding** *(user)*: the normal in three channels, its height in alpha
  (`research/2026-11-09-content-preparation-cost.md`). Refused: BC3, a normal at 5:6:5.
- **A loose chain is whole in BC7** *(user)*.
- **Every chain the store keeps is whole** *(user)*, so a slot reads every level from the store and none from the file
  (`research/2026-11-17-store-chain-forms.md`).
- **A BC7 file is read as it is, both BPTC spellings one format in the encoding its slot reads**
  (`research/2026-11-30-bc7-decode-cost.md`). Refused: the file's `_SRGB` flag deciding. BC6H stays refused.
- **A BC7 file's chain keeps its finest as the file holds it**. Refused: the finest encoded again, a second generation
  of loss.
- **A block's alpha has one reader, rounded to the nearest byte, and BC2's and BC3's colour is four colours whatever the
  endpoints' order**, as
  [EXT_texture_compression_s3tc](https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt)
  states both. Refused: rgbcx's `unpack_bc3`, which floors the alpha and takes BC1's three-colour branch.
- **A coarser level is encoded on the host in the file's format**, through rgbcx and bc7enc
  (`research/2026-11-13-preparation-cpu-by-codec.md`). Refused: an encoder of our own; encoding on the device.
- **A file is read and its chain built on a worker**, a slot standing in until both land, and a texture the device
  stands whole keeps standing while its file is read again.
- **A ground composite is made only of layers the device stands whole.** Refused: rebaking a chunk once a late layer
  lands.

## The backend

`components/rtxvulkan/`. `VulkanRenderer` is `Rtx::Renderer` over Vulkan. The folders are libraries as the
core's are, with `VulkanRenderer` and the owners beside it over all of them.

| folder      | holds                                                                                                 |
|-------------|-------------------------------------------------------------------------------------------------------|
| `shaders/`  | the GLSL, by the folder of the pass that dispatches it; `lib/` shared, `shared/` the backend's headers |
| `spirv/`    | the pinning and the kernel digest, a library the build runs                                           |
| `device/`   | `Device`, over a library a folder: `bringup/`, `lifetime/`, `memory/`, `queue/`, `diagnostics/`      |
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

- **`Device` owns the parts and no part names it.** Each takes what it needs, the `LogicalDevice` first; a pass takes
  the `Device` whole and asks the part, so there is one way to each thing. A lost device is described by whoever stands
  as its `LossReporter`, the one call back up. Refused: a `Device` every part holds, whose folders reached one another
  through free functions a later one defined; and narrower parts for each pass, a hundred constructors that enforce
  nothing new.
- **What a submit may still read waits where it ends**: a handle in the `Graveyard`, a range of memory in its allocator,
  both stamped off the one clock, the `Timeline`, which the host never reads off the queue on the frame path. A wait is
  the `CommandPool`'s alone and collects the handles first, then the memory they were bound to. Refused: a graveyard
  over both, which tied handles to the allocator's types; and a destroyer thread, its destroys measured cheap
  (`research/2026-10-22-crossing-worst-frames.md`).
- **A frame's epoch is what the last wait left** *(user)*: a slot is free on a frame the frames drawn decide, never the
  card's speed. Refused: a poll of the queue as a frame opens, which `repeat` cannot see.
- **A missing required feature refuses the device; an optional extension is taken whole or not at all.** Refused: the
  kernels narrowed to what Vulkan guarantees of a workgroup.
- **A pipeline borrows its layout of the pass that made it** (`PipelineLayout`). Refused: a layout a pipeline, sixty of
  one statement.
- **A channel is laid out once and rests in `GENERAL`, and a frame hands its channels over by one dependency**
  (`GBuffer::handOver`), not a barrier an image.
- **A zone states how often a frame opens it, and the timer holds it to that** (`frameOpensMax`). Refused: a bound on
  the frame's total alone, by whose slack other work was filed under a zone's name.
- **The loader's entry points, not the device's**: `volkLoadDevice` rebinds the process to one device, which the GPU
  tests' second devices would call through.
- **The pipeline cache is a file named for the driver and the shaders**, checked by a header of its own before the
  driver sees it.
- **The GPU tests keep the driver's cache in the build**, as the harness does, since a wrong compile stands in it until
  it is emptied (`research/2026-12-25-nvidia-one-wrong-compile.md`). Refused: the driver's shared cache, which emptying
  takes from every other program; a failed shard run again from empty caches, a cold compile on every red run.
- **Buffer markers in every build, NVIDIA's checkpoints on request** (`OPENMW_RTX_BREADCRUMBS`).
- **An owner of device objects buries them in one order, its destructor's**, and its move assignment is the destructor
  and then the move constructor (`takeOver`). Refused: a defaulted assignment, which ends members in the reverse order.
- **`FrameRing` keeps two frames in flight.** The swapchain is made again once the drawable settles, and present fences
  are taken in either spelling of the maintenance extension, never both, as DXVK takes them.

### Device memory

- **Host writes are staged on every card**, as D3D12's upload heaps split it. Refused: writes mapped into video memory,
  whose window NVIDIA's Windows driver budgets at nought (`research/2026-11-10-host-writes-on-three-machines.md`); a
  transfer queue.
- **Setup work is a batch written into the device's staging ring**, riding the next submit, and **every staged write
  goes through `Uploads`**, which orders it behind the batch that carries it. Refused: a pool a frame slot; each writer
  ordering its own copy.
- **The video heap's budget is a type of its own on the device's thread** (`MemoryBudget`), its cap a rule over counts
  with no device (`contentCapOf`), which a test reaches.
- **Device memory is made off the frame where it can be kept**: a buffer that grows with its batch doubles within its
  room (`grownWithin`), and a staging block past the kept size goes back only once idle, as jemalloc's dirty pages decay
  (`research/2026-11-17-longest-frames.md`).
- **A buffer that grows is whole from its constructor and grows by one verb** (`GrowableBuffer::ensure`). Refused: a
  verb a rule, chosen at each call.
- **Images used inside one stretch of the frame share memory** (`ImageArena`). Refused: a frame graph, whose other gains
  a fixed order does not use.
- **A texture's image and sampler stand apart, paired at each read**: AMD's Windows driver hung on a combined array
  (`research/2026-11-09-separate-samplers.md`).
- **No sparse residency and no defragmentation.** Sparse binding rounds every small texture up to 64 KiB pages and its
  bind cost is erratic; content stands in slots by size class, and a slab moves between classes.
- **Refused in the device's memory**: trailing blocks given back; a view scene's texture array at its table's room; a
  growth owed by the heap its memory landed on; byte counts by the allocator's rounding; and by the user, textures
  shared across scenes, 16-bit indices, one bottom level per template
  (`research/2026-10-22-instances-per-placed-model.md`). **Not now**: a resting allocation's priority lowered
  (`VK_EXT_pageable_device_local_memory`), which RADV lacks.

### Content's memory

- **Content's device memory is one arena of chunks, cut into slabs by size class** *(user)* (`ContentArena`,
  `SlotLedger`), as memcached cuts its memory, the chunks made and freed on a thread of their own (`ChunkSupply`).
  Refused: pools a use, which starved one kind beside another's room; a take a texture, whose holes refused small takes
  (`research/2026-11-16-handheld-content-pool-fragmentation.md`).
- **The arena's cap keeps room for one essential growth** *(user)* (`OwedGrowth`): the budget less what the process
  holds outside the arena, the frame's gap, the largest growth an essential table owes and one chunk in transit
  (`research/2026-11-16-device-memory-budgets.md`). Refused: every owner's growth summed; no reserve.
- **The arena's blocks are counted whole**, and what the process holds outside them as the driver states it
  (`research/2026-11-18-device-memory-as-the-system-counts-it.md`). Refused: ranges as held, which read a block's free
  runs as room.
- **What a frame cannot go without is essential and never refused**; content stands in the arena under the cap.
- **A refused block is the device stating its room** (`ArenaBlocks`): the plan is held to what the arena held, and the
  device asked again after a wait that doubles.
- **On a unified device the device and the caches split the system's memory** *(user)* (`SystemShare`): the device is
  held to what it holds and what the system leaves beside it, averaged over a minute. Refused: the bound read each
  second; a fixed split; the kernel's pressure stall figures, which report a stall once it has happened.
- **A class's slab is the shortest power-of-two run of pieces that holds eight of its slots, a chunk at the most**
  *(user)* (`SlotLayout::slabPiecesFor`), as Linux's slab allocator sizes one, and **a piece is a mebibyte** *(user)*
  (`research/2026-12-02-what-the-arena-holds-in-no-slot.md`). Refused: a slab either a piece or a whole chunk, and
  larger pieces, both of which held hundreds of MiB in no slot.
- **What gives memory back never waits on the cap** (`ArenaBlocks::RoomUse`), as the kernel opens its reserves to what
  frees memory. Refused: every operation held to the cap, under which a lowering waited for the room its own source
  held.
- **One drain search for a run of any length** (`SlotLedger::drainFor`), moved a frame's copy share at a time, as VMA's
  defragmentation runs in passes; an arena past its cap gives a free chunk back or drains one (`ArenaBlocks::close`).
  Refused: a new block to move into, which gives nothing back; a bias below every texture's want, as Unreal's `MipBias`.
- **A drain takes a slab whoever owns its slots, and a scene is handed over while it holds room up** *(user)*, with a
  bound on the wait (`Residency::sSceneWaitsMost`).
- **A slot is reserved until its operation ran, then live**, and no operation of a hand-over gives back a slot the
  hand-over reserved: a copy reads what stood before its hand-over.
- **The geometry has one host copy, for one hand-over** (`MeshArrivals`), as Unity frees a mesh's system copy once
  uploaded.
- **A static mesh is the one its content is**, filed under a digest of its arrays. Refused: the drawable as the key,
  which matches only while its template lives.
- **A bottom level is built loose into its slot and copied tight into another once the device answers its size**
  (`BottomLevelStore`), as RTXMU does. Refused: storages of their own beside the arena.
- **`DeviceScene` is everything one scene is traced against**, the world's or a picture's. A table the host rewrites has
  a copy a frame slot; what only arrives is one copy written behind every frame in flight.
- **The glossy lobe's images exist on every install** *(user)*, since a scan cannot see a map a model names in its own
  file.

### Chains and upscalers

- **`TraceChain` is everything one camera's trace writes at one extent**; the world has one, `PictureTracer` one for the
  interface's pictures. **`DisplayChain`**: bloom, exposure, glare, tone, debug lines; the GUI draws after it.
- **The sprite list has room for the sprites no report has counted** *(user)* (`SpriteListSize`), since a report lags
  the frames in flight and a cell arrives with its emitters in one. Refused: the share for every sprite on every frame;
  the list held at its cap, as Nanite's fixed budget
  (`research/2026-12-05-the-sprite-list-outgrown-at-a-cells-arrival.md`).
- **A frame with no past is shown at what it meters** *(user)* (`MeasuredExposure`), Unity HDRP's rule at a history
  reset; that frame is traced and not shown (GitHub #86, #87). Refused: a bright day's exposure to open from; a start by
  the hour and the place, a guess (`research/2026-12-02-the-eye-at-a-cut.md`).
- **What the eye sees of a glow, a sheet and an additive blend is shown at one value whatever the exposure** *(user)*
  (`SHOWN_WHITE`, GitHub #80), as Unity HDRP's emission at an exposure weight of nought. Refused: a weight between
  nought and one, a number chosen by eye.
- **A lamp's own model is lit at the flame's scale near the flame and at the room's away from it** (`lampHeld`, GitHub
  #123), by the share of its view the flame fills. Refused: the flame's scale over the whole model, which darkened a
  candle's dish on a lit table; the model left out of its lamp's light, which leaves the wax dark. A light with no
  model, a spell's or a glow's, holds nothing.
- **Night-Eye's lift is light the composite adds before the upscaler, at the glow's white** *(user)* (`liftLightOf`,
  GitHub
  #106), and the meter takes it back so no exposure adapts it away. Refused: the lift laid over the picture after the curve,
  which showed the upscaler's jitter; vanilla's lift kept exact on a dark surface; its reads skipped while Night-Eye is
  off *(user)* (`research/2026-12-15-night-eye-lift-and-the-upscaler.md`).
- **`Upscaler` is FSR's passes from AMD's headers or DLSS Ray Reconstruction** through the driver's NGX and the player's
  library; a `dlss` refused fails the start. Refused: an `auto` that falls back.
- **DLSS means Ray Reconstruction**; its guides come from one pass, as RTX Remix hands them. Refused for it: water left
  unblended or split at random, and the demodulated channels dropped
  (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`). Not handed to it, and not measured: a specular
  hit distance, and the colour before transparency.
- **What NGX allocates is frame memory the reserve counts**, measured off NGX's stats. Refused: NVIDIA's table as a
  constant.

### The bounce

- **One bounce, no deeper path** *(user)*, and **every eye hit traces its bounce**
  (`research/2026-11-05-room-ambient.md`, `research/2026-10-03-bounce-rate.md`); a room's record is not its light where
  one is traced *(user)*.
- **No reuse of the bounce**: ReSTIR GI's gained nothing once the denoiser kept a rare bright sample's light, and added
  bias.
- **Several bounce rays a pixel, averaged** (`[RTX] bounce rays`), as NVIDIA's NRD sample
  (`research/2026-11-01-bounce-rays.md`).
- **Indirect lighting can be turned off** (`[RTX] indirect lighting`): a kernel apart (`unbounced.comp`) stands the
  ambient under one occlusion ray.
- **A bounce's landing reads no normal map and takes its lobe as diffuse** (`lobeAsDiffuse`), as Unreal's surface cache.
  Refused: the lobe dropped, a metal black in the bounce (`research/2026-11-19-one-kernel-registers.md`).
- **A landing's diffuse half keeps what its lobe did not reflect** *(user)*, as Fdez-Agüera splits a surface's response
  (JCGT 8(1), 2019). Refused: the sum, which returns more than it met (`research/2026-12-01-shading-once-a-surface.md`).
- **A draw's azimuth goes through `phasorAt`**: Vulkan bounds `sin` and `cos` inside `[-π, π]` alone.
- **A frame's rays take the next steps of the golden-ratio turn** (Wolfe et al. 2022). Refused: a hash a ray.

### The denoiser

`denoise/` runs where the renderer filters the frame, each history held to the frame before's surfaces.

- **The bounce's diffuse light**: an accumulator held to a fast mean (ReLAX's clamp), a disoccluded surface taking the
  occluder's history (Zeng et al.), NRD's history fix, then SVGF's and ReLAX's wavelet. **The shadows**: FidelityFX's
  Shadow Denoiser. **The glossy light and the layers**: temporal filters holding a slow mean.
- **Where a lamp moved, came or went, the bounce's history is dropped by how much of the lamp's light changed there**,
  A-SVGF's antilag with a gradient the host knows exactly. Refused: the clamp alone; gradients re-shaded from samples.
- **A rare bright bounce is held to a ceiling of the frame's white and the rest dropped**, as Lumen's `MaxRayIntensity`.
  Refused: ReBLUR's ring on every history, which doubled the bias
  (`research/2026-11-13-a-bright-emitter-in-the-mages-guild.md`).
- **A frame with a sea composes in the cascade, and its split pixels are blended after it** *(user)* (`SplitBlendPass`),
  as Quake II RTX interleaves its fields. Refused: the composite pass on every frame of a cell with water
  (`research/2026-12-01-air-readers-and-split-blend.md`).
- **The glossy and the pane histories span half a second and at most 32 frames** *(user)* (`LAYER_HISTORY_SECONDS`), as
  NRD sizes a history from seconds. Refused: 32 frames at any rate, a long trail on the handheld
  (`research/2026-12-01-history-gathers.md`).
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

- **Every stage is a compute dispatch on every device**: AMD's Windows driver drew a ray generation stage wrong
  (`research/2026-10-19-amd-windows-driver-faults.md`). The fog's two ray passes are dispatches as well: a third shorter
  than as launches on RADV, which stacks a launch's ray queries in scratch memory, and up to 0.14 ms longer on AMD's
  Windows driver (`research/2026-12-29-gpu-pipeline.md`). The sprites' traces stay launches, no faster as dispatches.
- **A stage a kernel, in one fixed order**, the channels between them, as Quake II RTX traces its stages: one kernel
  carrying every walk's record spilled (`research/2026-10-21-amd-integrated-stage-times.md`). Refused: a wavefront with
  queues; every point's light stored.
- **No kernel spills past its ceiling, in any tuple** (`RtxVisibilityKernelsTest`): each driver's ceilings only fall
  (`research/2026-10-22-amd-integrated-spill-ceilings.md`). Refused: a recorded figure a kernel and tuple, which goes
  stale.
- **Every pipeline captures its statistics**, the game's too, so a player's log names a kernel that spills
  (`research/2026-11-13-pipeline-statistics-cost.md`).
- **Few places a module starts a ray query** (`queryScene`), held by a test: AMD's Windows compiler writes a whole
  traversal at each (`research/2026-10-19-amd-windows-trace-compile-memory.md`). A committed triangle's corners are read
  off the scene's vertices, since that driver fetches them wrong.
- **A stage's phases are loops of their own**, so only one walk's records stay live across a traversal
  (`research/2026-10-30-amd-handheld-stage-times.md`). Refused: `media`'s two marches as one loop
  (`research/2026-12-01-media-water-sprites.md`).
- **A ray is asked at its turn, and what a traversal does not read is not held through it**: a stage's registers are its
  waves (`research/2026-11-15-radv-wave-tiers.md`, `research/2026-11-15-fog-scatter-turns.md`).
- **A stage whose rays wait on no other's answer works out its light before the first one**, as NVIDIA's best practices
  ask (`research/2026-11-30-stage-records-and-stores.md`).
- **`resolve` is one function, its phases in the order the registers were measured to allow.** Refused: a function a
  phase, eight or more parameters each.
- **The surface a pixel is the hit the trace stored**, resolved again by later stages, as Falcor's visibility buffer,
  and `direct`, not the trace, resolves and shades the solid first (`research/2026-11-19-one-kernel-registers.md`).
  Refused: tracing the eye's ray again; the resolved surface stored, nearly twice the bytes; a shading stage of its own.
- **The eye peels `PEEL_DEPTH` layers** *(user)*, the first `PEEL_LAYERS` lit by rays of their own and the rest out of
  the froxels they stand in, as RTX Remix resolves 32 surfaces along a primary ray (GitHub #80). A pane by its material
  is lit by rays only as one of the first `PANE_RAY_LAYERS` *(user)* (`research/2026-11-30-panes-and-paint-bench.md`).
  Refused: a deeper budget lit by rays.
- **One traversal of the eye's peel keeps the `LAYERS_KEPT` nearest layers it meets**, Gribble et al.'s multi-hit
  traversal (JCGT 2014).
- **One stack of layers for both eyes** (`PaneStack`), since `over` is associative. Refused: a stack an eye; the peel's
  queue in shared memory, which caps RADV's waves (`research/2026-11-30-stage-records-and-stores.md`).
- **A see-through hit's coverage is the diffuse's alpha alone**: the dark map's read held registers in every stage that
  walks past a pane.
- **A layer under the water takes its column's shafts from `media`**, as Frostbite's volumetrics light transparents
  (Hillaire 2015). Refused: a march a layer, which spilled (`research/2026-11-12-panes-column-ratio.md`).
- **The landing and the sea's walk are stages of their own over the pixels and tiles that need them**
  (`research/2026-10-21-nvidia-stage-costs.md`, `research/2026-11-02-water-stage.md`,
  `research/2026-11-09-walks-resolve-once.md`).
- **Every water pixel splits on two checkerboard fields**, one the mirror and one the bed, as Quake II RTX's
  `reflect_refract.rgen`.
- **The frame stored as two dense half-images** where the denoiser reads (`shaders/shared/fields.h`), and a pixel whose
  surface is one in both reads across them.
- **Work only where there is some**: `media` and `panes` dispatch indirectly over the tiles `visibility` lists,
  FidelityFX's classify and compact.
- **A kernel a class of tile, not a frame**: each tile is listed under the most its solids ask (neither maps nor a
  relief, the maps, a relief), as Uncharted 4's deferred pass runs a permutation a tile (El Garawany 2016). Refused: a
  branch on the material in one kernel, which holds the maps' registers on every tile.
- **Specialization constants, not branches, remove what a frame or a tile cannot use** (`lib/variants.glsl`), only where
  the code they remove holds registers: the sea for the frame, the maps and a relief for a class of tile
  (`research/2026-11-20-sea-kernels-cost.md`). The sun, the moons and a mod's maps are runtime tests.
- **Every driver draws its first frames on the full kernels**; the frame's own tuple compiles behind them and takes
  over, as Godot's ubershaders and Dolphin's hybrid mode. Refused: every tuple ahead of the first frame, minutes and
  gigabytes at a first start. A stage's tuples that its module reads alike are one kernel (`TraceKernels`).
- **Stages that share a zone open it once** (`recordStages`). Refused: a zone a stage, which splits the `direct` row
  kept records compare.
- **A frame's air is traced for its readers** (`VisibilityConstants::mAir`). Refused *(user)*: a froxel's rays gated by
  what reads that froxel; the froxels past every surface left untraced.
- **A chain under a written image is one dispatch**: AMD's single-pass downsampler, its lanes sharing through shared
  memory alone. Refused: a blit a level, whose drains raised the p99; the downsampler's quad swaps, which Vulkan does
  not promise (`research/2026-11-13-mip-chains-in-one-pass.md`, `research/2026-12-03-downsampler-shared-memory.md`).
- **Exact numbers over smaller ones**: no f16 arithmetic, no snorm16 normals; a surface's normal is a code of two
  twelve-bit fields (`packSurfaceNormal`), exact as a float.
- **No reuse of direct light**: only the held lamps' visibility is noisy, which the shadow denoiser filters.
- **The lamps' draw is two strata, their visibility one fraction**: the lamps the tile's rays reached most the frame
  before and the rest, as Unreal's MegaLights guides its samples, weighed by Heitz et al. 2018's ratio estimator.
  Refused: a bit field a stratum; ReSTIR's reuse with visibility (`research/2026-11-13-lamp-strata.md`).
- **A held lamp's ray counts by its share of the light over its odds** (`HeldLamps::mWeight`): a glossy surface draws a
  lamp by its highlight too, so a draw's share may stand below nought (`packLampedShare`). Refused: the share clamped,
  biased; a scale a pixel, which the denoiser's neighbours read by their own; the diffuse light alone as the odds, whose
  highlights are fireflies; a second lamp and ray, dearer.
- **8x4 invocations at 32 lanes**, AMD's advice for ray queries on RDNA.
- **Every store of an image or float goes through the census** (`lib/census.glsl`): the harness's modules count each NaN
  or infinity, which `check` asserts away; the game's modules carry none.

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
simulation time, game time and the sky's clock. A cut — a teleport, a worldspace change, a time skip — resets every
history.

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
carries an expected failure to the thread that waits for it.

## Contracts

A contract every caller in the tree keeps is an assert: the order of the steps (`Rtx::Stepped`, the phase machine),
which thread owns what, that every hold and slot is counted. Data the world supplies never is. Configuration the
renderer cannot run with throws `Rtx::InputError`; a machine that cannot run the backend throws `Rtx::Unsupported`,
naming what is missing; a device that refuses throws `Rtx::DeviceError`. A lost device or a wait that never ends crashes
where it was found, so the report shows it.

- **A hang's dump is taken by the monitor from outside the game**, as Crashpad's `generate_dump` and Firefox's
  `HangMonitorParent`. Refused: the game dumping itself; a thread the monitor starts in the game, which waited on a
  loader lock the stall could hold.
- **Every wait between the game and its monitor ends when the other side is gone**, with a last-resort bound. Refused: a
  timeout a slow side passes.
- **The monitor holds the game by what no other process is handed** (`Platform::ProcessHold`): a pidfd, a handle on
  Windows, and on a Linux below 5.3 the id and the start time.
- **A run under a tool that holds the game up names its own hang limit** *(user)* (`--hang-seconds`). Refused: a pause
  over the start, which hides a real hang for a tool's sake.
- **The crash notes are a leaf library** (`openmw-crash-notes`): every error the renderer throws carries the thread's
  note, since by the fatal box it has unwound.
- **The log's listener is assigned under the log's own lock** *(user)*, which every reader of it already holds (Core
  Guidelines CP.2). Refused: an atomic or a second mutex about the listener alone.
- **A file is read whole and written whole** (`Platform::readWhole`, `writeWhole`): a temporary renamed over the target,
  synced for what a person keeps.

## Harness and tests

`openmw-rtxtool` drives a real game headless. `RtxTool::Session` is both the engine's host and the renderer's run: it
places the world at a stop, moves the camera a frame at a time, holds the clock and the weather, and measures each
frame. The instruments (`instruments/`) know nothing of a world; the model (`model/`) is what a run visits and records;
over it stand what a picture is held against (`pictures/`), what the command line says (`line/`) and a watched run's
keys (`window/`), each a library that knows no engine. What drives the game (`hosted/`) is the program's alone.
`AGENTS.md` lists the commands.

| binary             | holds                                                    |
|--------------------|----------------------------------------------------------|
| `components-tests` | the core, the harness's parsing, the crash notes; any machine |
| `openmw-tests`     | the game side: the renderer, the mirror, the terrain     |
| `rtx-gpu-tests`    | what opens a device; fails without one                   |
| `crash-tests`      | every way a game ends, and the report the catcher left   |

- **A stop's own time begins on the frame after its world stands whole**, its clock held from the move. Refused:
  counting from the stop's first frame, under which two runs of one binary drew one place differently.
- **A stop is a place, a schedule and what it writes** (`RtxTool::Place`, `Stop`, `View`), its motion one of standing, a
  route or a track, and its span one of frames, seconds or until closed (`Motion`, `BenchSpan`). Refused: optionals and
  a sentinel side by side, each reader deciding which wins.
- **A verb's plan is a function of its line, and the run's host makes its folders, writes the settings and asks the
  process** (`HostedRun`, `runHosted`), so every plan is made under test, with no engine, and leaves nothing behind.
- **A run is a sequence of phases, one step a way a stop ends** (`RunSequence`), and a profile the upscaler cannot trace
  is refused as the renderer is made (`refusalOf`).
- **An A/B ends at the first leg that ran under another premise than its side's first**, and takes the lower median of
  its legs, a figure some leg measured
  ([`statistics.median_low`](https://docs.python.org/3/library/statistics.html#statistics.median_low)). Refused: every
  leg tabled as one switch's difference.
- **A run's record carries its premises, and `benchab.py` refuses two sides that differ in one**, as Google Benchmark
  writes a run's [context](https://github.com/google/benchmark/blob/main/docs/user_guide.md) beside its results.
- **A tour's column is covered by a frame that lacks nothing, whether or not content arrived on it** *(user)*
  (`Rtx::WorldLack`). Refused: the frame a stop measures after, which a column whose stream never idled never showed.
- **A tour flies as the game streams, not settled**: settled, a hand-over stood far longer on the handheld's dense legs
  (`research/2026-12-02-a-tour-flown-settled.md`).
- **A tour asks the game a place to stand in the rooms it visits and in no other** *(user)* (`WorldMap::mEyeIn`): the
  game answers by loading the room. Refused: the place read off the doors, a second copy of the game's rule.
- **A place's figures are what stood, the most and what was spent** (`RtxTool::BenchPlace`, `RtxTool::Counters`): a
  level at the place's end, a peak over its frames, and counts differenced between two places, so the loading between
  them is counted; what the host hands the device is counted where every write of it is staged (`Batch::reserve`).
  Refused: sums over the frames a stop measures, which left out every covered frame.
- **A run's record names the session that carried its picture** *(user)* (`BenchHeader::mSession`), and its report says
  a remote session's figures are not ones to quote (`research/2026-12-05-tours-of-the-desk-and-the-handheld.md`).
  Refused: a measured run that fails in a remote session, on a cause not proven.
- **A content's known findings fail no tour** *(user)* (`files/rtx/expected/`), as web-platform-tests' expectation
  files. Refused: every refusal a fault, under which no mod list's tour could pass.
- **The harness digests a mesh only where the host asks for digests** (`MeshTable::keepDigests`). Refused: a digest of
  every mesh the game adds; the device's buffers read back.
- **The hold is held to its own clock, and the zone around it is read and not asserted** (`queue-held`): Vulkan lets a
  timestamp be written "at any stage that is logically later" ([Timestamp
  Queries](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps)). Refused *(user)*: the zone
  held to the time asked; a fixed allowance (`research/2026-12-01-hold-zone-clocks.md`).
- **A table is tested through the contract of what owns it**, and a wait is told from none by a delay
  (`Testing::HeldSubmit`). Refused: friends of the tables, which test what a refactor breaks; a latch in place of the
  delay, under which a call that never waited passes.
- **Every waiting loop of a test has a bound** (`Testing::WaitBound`), past which it fails naming what it waited for.
- **Qt's painting pool is off under ThreadSanitizer**, since Qt is built without the sanitizer. Refused: a suppressions
  file, which hides a race rather than the pool.
