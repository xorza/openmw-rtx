# The ray tracing renderer

The map: the ray tracer's parts, who owns whom, the order a frame is made in, and the decisions about its shape. A
decision is one bullet: the choice, what was refused and why, and its source; *(user)* marks one the user made. The
headers hold the detail and `.notes/research/` the measurements. The tree's own words (walk, stand, hand over, hold,
slot, run, ring, epoch) are in [`components/rtx/GLOSSARY.md`](../components/rtx/GLOSSARY.md).

Each system's decisions stand in a document of its own:

- [`docs/scene.md`](scene.md): the core's scene, the cell ring, and the world a frame is told
- [`docs/light.md`](light.md): the materials, the bounce, the denoiser, the upscalers, the shaders
- [`docs/content.md`](content.md): what is read from files and made of them, and the content store
- [`docs/memory.md`](memory.md): the caches' budget, residency, and the device's memory
- [`docs/navigator.md`](navigator.md): where actors can walk, its tiles, and their preparation
- [`docs/interface.md`](interface.md): the interface's backend, HDR, the live scale and font size
- [`docs/harness.md`](harness.md): `openmw-rtxtool` and the tests
- [`docs/vitals.md`](vitals.md): what the game knows of how it is doing, and who is told
- [`docs/build.md`](build.md): the build; [`docs/settings.md`](settings.md): the settings; [`docs/look.md`](look.md):
  the launcher's look

## What the fork is

Upstream OpenMW stays the host engine: cells, references, physics, scripts, animation, weather, GUI logic. The ray
tracer draws the whole picture, and is the one renderer the game starts: any failure ends the start in the fatal error
box. The OpenGL renderer stays built so that upstream's code merges as it stands, changed only by what
`.notes/UPSTREAM.md` lists.

The target is NVIDIA Turing and AMD RDNA 2 and later, through Vulkan's ray tracing. The light is filtered by the
renderer's own denoiser under AMD's FSR, or by NVIDIA DLSS Ray Reconstruction.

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
  components/disk                the one way to a file
  components/contentstore        what is derived from the content, kept across sessions
  components/nav                 the navigator: where actors can walk (docs/navigator.md)
  components/myguirtx            MyGUI's backend over Rtx::GuiRenderer
  components/crashcatcher        the crash catcher: a Crashpad monitor process
  apps/rtxbuild                  what the build computes: shaders, tables
  apps/rtxtool                   the harness: drives a real game headless
```

The game's library, `openmw-lib`, holds the seam and names no renderer behind it. The ray tracer's game side stands over
it as `openmw-rtx-game`, and each program links the two and hands the engine its host, which makes the renderer:
`PlayedHost` in the game, `Session` in the harness.

A Vulkan fact in `components/rtx` or `apps/openmw` is a bug: the backend keeps Vulkan's headers to itself, so a file
that names one fails to compile on Windows, which has none of its own. The loader is opened at the first instance, so
the game starts on a machine without one and says what is missing. Two places create a backend: `RtxRenderer` and the
harness. OpenSceneGraph stays the content loader whatever draws.

- **A library a folder, each naming its direct dependencies** *(user)*, and one statement of the graph
  (`cmake/Libraries.cmake`), as GN and Bazel hold a target to what it names
  ([`gn check`](https://chromium.googlesource.com/chromium/src.git/+/47.0.2493.2/docs/gn_check.md)). Refused: a linear
  chain, which grants every layer all that precede it; a library a subsystem, which leaves the folders inside it to a
  test alone.
- **Three checks hold the graph, each seeing what the others cannot**: CMake refuses a cycle of targets,
  `SourceTreeTest` an include from a library not named, `omw build` a symbol only such a library defines. Refused:
  lld's [`--warn-backrefs`](https://lld.llvm.org/ELF/warn_backrefs.html), which misses a call whose archive is already
  in; Clang's `-fmodules-decluse`, which MSVC lacks.
- **The fork's own code is computed, never listed**: the source rules read its folders from the graph, where a folder of
  upstream's says so (`UPSTREAM`), and the driver asks which files upstream's master lacks, so a new part is held to
  every rule from its first build. Refused: a list of folders beside each check. There were four, no two agreed, and one
  left out 444 files.
- **What reads the game's headers is linked as objects, a folder a library still**: the game's own library is one of
  objects, and an archive over it would leave its calls down to the link's order. `run/`, what a run is made with, reads
  none of them, so the harness's libraries and `components-tests` link it with no engine.
- **The played game is a host too** *(user)* (`PlayedHost`), so the engine always has one and names no renderer.
  Refused: the engine making the ray tracer, which holds the game and the renderer in one library; the host in the
  engine's constructor, which changes one more line of upstream's for what an assert in `go` holds.
- **The base is libraries, and the content loader is one** *(user)*. The log, the files, the virtual file system and the
  crash catcher stand below `openmw-components`, a library a folder, so what needs a log is not handed the scene graph.
  The folders that read and hold the content include each other in one cycle and stay whole; the graph's check counts an
  include of any folder that is no library's as one of theirs. Refused: settings, archives and SDL as libraries too, as
  nothing asks for one alone.
- **`openmw-components` stands above the settings' vocabulary** (`components/upscaling`, `nav/types`), whose types the
  settings store, and below the ray tracer and the rest of the navigator.
- **A part is named by what it knows** *(user)*. It carries the ray tracer's name when it names a ray, the traced scene,
  the renderer's frame or its shaders, and what names none of these lives with its subject. Refused: a name by who uses
  it, which every new caller changes, and which led a second user to write a copy. Two names stay all the same:
  `openmw-rtxtool` *(user)*, which also reads as the tool of OpenMW RTX, the product; and the content store's `RTXC` and
  `RTXV`, which are the file format.
- **What is general is `components/common`**, a library a concern (`language`, `bytes`, `hash`, …) over the standard
  library and glm alone, which `openmw_add_library` holds: with no dependency to pile up it cannot become a folder for
  anything, as `misc` was.
- **A general type is spelled bare and a general function with its namespace** *(user)*: `Result`, `Common::alignUp`. A
  header ends with a `using Common::Result;`, as WebKit's [WTF](https://bugs.webkit.org/show_bug.cgi?id=31618) does, so
  the linker still tells it from a library's type of that name, and `omw lint` refuses the long spelling. Refused:
  functions as well, since any other of that name in reach hides a bare one, a class's own above all.
- **What asks the system for threads is `components/threads`**, over `components/platform`, and no part of `common`.
- **The fork's maths is glm's, by its own names, and OSG's vectors end where the scene graph does.** Upstream is moving
  to glm part by part, so each merge would add conversions, and a header shared with GLSL now writes `v.x` as a shader
  does. What reads the graph converts on its way out through `components/convert`, which also holds the one cast that
  reads an array of the graph's in place. OSG's vectors stay in what upstream's code asks (the seam, the framing, the
  navigator's questions) and in the matrices a walk multiplies. Refused: staying on OSG; vector types of our own, a
  third vocabulary.
- **A result does not move for a library's sake.** A point goes through `Common::transformPoint`, summed from left to
  right as OSG does, where glm's own product adds in pairs and rounds otherwise. `v.length()`, which compiles in glm and
  answers the count of components, is refused by a query check of `.clang-tidy`. What did move is the last digits of the
  moons' places and of the angle the sun's glare fades over.

## The seam: `MWRender::Renderer`

The one interface the game talks to; read its header first. The game describes each frame as a `SceneFrame` in the
content's own numbers, and pictures away from the eye (the local map, the doll, the world map) are seam types too.

- **Nothing below the seam is abstracted**: contexts, swapchains and acceleration structures belong to one renderer. A
  pure virtual is a question both renderers answer, a default body an empty answer one has no work for.
- **The Vulkan backend's namespace is `RtxVulkan`** *(user)*, and the core's `Rtx`, so a name says which side of the
  boundary it is on, and a name of the core's is spelled `Rtx::` in the backend. The headers GLSL reads too cannot
  spell it: `shaders/shared/hosttypes.h` opens the core's shared names inside the backend's, alone in doing so. Refused:
  one namespace for both, in which a tag of each side by one name was one type.
- **One presentation** (`Framing::Presentation`): each renderer draws at `[Video] resolution` and shows it scaled into
  the window; the GUI, the projection, the pointer and Lua read the frame from it.
- **A request answers its own refusal**: the call does the work or says why not; modes and settings keep
  `RenderSupport`'s declaration, which the settings window and the launcher read.
- **The frames are paced by `FramePacer`, which the renderer holds.**
- **Who rings the water is decided above the seam and carried by the frame** *(user)* (`WaterWakes`,
  `SceneFrame::mRings`). Refused: a seam call for an actor that changed cells, which left the ray tracer asking the
  world inside its frame beside the Lua worker.
- **A seam call that may not fail is `noexcept`** (Core Guidelines E.12). Refused: a throw into `Engine::frame`'s catch,
  which repeats the cell change over a renderer stopped mid-frame.

## The game-side owner

`apps/openmw/mwrender/rtx/`. `RtxRenderer` drives each frame itself, with no viewer and no cull, through a phase state
machine every entry point asserts. `WorldMirror` mirrors the scene graph into the core's scene and runs the cell ring;
`SkyReader` turns the game's sky into the core's `WorldReading`; `ViewQueue` makes the pictures in the interface. Its
folders are `run/` (what a run is made with and reports), `world/` (the mirror and the sky), `content/`, `view/` and
`frame/` (a frame's own bookkeeping).

- **Two hosts, one renderer**: a played session and a harness run reach it through one record (`RtxSetup`), the host
  answering per frame what to sample, keep and report. The settings are derived once (`RtxSettings::derive`); the core
  reads none.
- **Settings apply at the next frame** (`FrameSettings`), so a rebuild that fails is reported there. Refused: a rebuild
  inside the settings window's call, whose failure ended the process.
- **Jumps are told by stable identity** (`SceneUtil::StableIdentity`). Refused: the node's address, which a new node can
  reuse.

## The core

`components/rtx/`. What is true of Morrowind's content, of light transport and of what the scene is, written once for
every backend. A folder is a library and names the libraries it includes from in its `CMakeLists.txt`, a folder inside
another one of its own.

| folder              | holds                                                                   |
|---------------------|-------------------------------------------------------------------------|
| `shaders/`          | the structures core C++ and GLSL both read                               |
| `base/`             | what the rest shares: errors, hold tiers, the device's epoch, the frame's extents |
| `gui/`              | what draws the interface, as MyGUI's backend asks it                     |
| `image/`            | a texture file read: its description, texels, alpha, levels and painted light |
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
- **A rule is a type of values in and values out, and what needs a device, a world or a thread calls it**, Bernhardt's
  functional core ([Boundaries](https://www.destroyallsoftware.com/talks/boundaries)), so each case is a row of a test.
  Refused: test doubles of the device or the world, which test the double.
- **A field list several walks need is one `constexpr` table of member pointers beside the fields**, until reflection
  writes it. Refused: an X-macro; the list restated in each walk.

## The backend

`components/rtxvulkan/`. `VulkanRenderer` is `Rtx::Renderer` over Vulkan. The folders are libraries as the core's are,
with `VulkanRenderer` and the owners beside it over all of them. `TraceChain` is what one camera's trace writes at one
extent, `DisplayChain` what follows it to the screen but the interface, and `DeviceScene` what one scene is traced
against.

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

- **`Device` owns the parts and no part names it.** Each takes what it needs, and a pass takes the `Device` whole and
  asks the part, so there is one way to each thing. Refused: a `Device` every part holds, whose folders reached one
  another through free functions; narrower parts for each pass, a hundred constructors that enforce nothing new.
- **What a submit may still read waits where it ends**: a handle in the `Graveyard`, a range of memory in its allocator,
  both stamped off the one clock, the `Timeline`, which the host never reads off the queue on the frame path. Refused: a
  graveyard over both, which tied handles to the allocator's types; a destroyer thread, its destroys measured cheap
  (`.notes/research/2026-10-22-crossing-worst-frames.md`).
- **A frame's epoch is what the last wait left** *(user)*: a slot is free on a frame the frames drawn decide, never the
  card's speed.
- **A missing required feature refuses the device; an optional extension is taken whole or not at all.**
- **A pipeline borrows its layout of the pass that made it** (`PipelineLayout`). Refused: a layout a pipeline, sixty of
  one statement.
- **A channel is laid out once and rests in `GENERAL`, and a frame hands its channels over by one dependency**
  (`GBuffer::handOver`), not a barrier an image.
- **A zone states how often a frame opens it, and the timer holds it to that** (`frameOpensMax`). Refused: a bound on
  the frame's total alone, by whose slack other work was filed under a zone's name.
- **The loader's entry points, not the device's**: `volkLoadDevice` rebinds the process to one device, which the GPU
  tests' second devices would call through.
- **The GPU tests keep the driver's cache in the build**, as the harness does, since a wrong compile stands in it until
  it is emptied (`.notes/research/2026-12-25-nvidia-one-wrong-compile.md`). Refused: the driver's shared cache, which
  emptying takes from every other program; a failed shard run again from empty caches, a cold compile on every red run.
- **An owner of device objects buries them in one order, its destructor's**, and its move assignment is the destructor
  and then the move constructor (`takeOver`).
- **`FrameRing` keeps two frames in flight.** The swapchain is made again once the drawable settles, and present fences
  are taken in either spelling of the maintenance extension, never both, as DXVK takes them.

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

## Loading

- **A load owns a span of the bar, and a load inside it a part of that span** *(user)* (`Loading::SequenceStack`), as
  Unreal's [`FScopedSlowTask`](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FScopedSlowTask)
  and Eclipse's [`SubMonitor`](https://eclipse.org/articles/Article-Progress-Monitors/article.html) nest. A step divides
  its own share and knows nothing of the others. The class keeps the bar from going back, so no caller has to: before,
  every step filled it from its start.
- **The start is one table under one loading screen** *(user)* (`Engine::load`): a new step is a line in it, and the log
  says how long each took. The archives are opened before the screen, whose own pictures and fonts are in them.
- **A start into a save or a new game opens it as the table's last step** *(user)* (`Engine::openSave`,
  `Engine::startNewGame`), so one wait has one bar. A new game leaves the loading screen's mode first, as it leaves the
  main menu's: its first scripts ask for `MenuMode`. A load asked for later, a door or New Game in the menu, has a bar
  of its own. Refused: a bar that remembers where the last load ended, which cannot tell the next step of one wait from
  a new wait.
- **The window is shown with its first picture** *(user)* (`Renderer::showWindow`), once the loading screen can draw
  and before any of its work. It stood empty while the device was made. The price: nothing is on the screen for about
  the first second, and a start that fails shows only its error. Shown first and then drawn, since on Wayland a window
  takes no picture before it is shown. By a call and not inside the first draw, which comes after the interface is
  laid out for the size the window had while hidden. Refused: a plain picture before the device stands, as SDL's window
  surface [cannot share a window with Vulkan](https://wiki.libsdl.org/SDL3/SDL_GetWindowSurface), and a splash window,
  one more that comes and goes.
- **The content files are read beside the window and the renderer** (`MWWorld::ContentRead`), which need nothing of
  them, by one thread. Until the reading ends, its store is that thread's alone, and nothing asks for a game setting.
  Refused: several threads, which would need a store a file and a merge that knows each record's rule, for a wait the
  renderer mostly hides; and starting after the first picture, 0.7 s longer on a large mod list for a picture that comes
  no sooner.
- **Both logos play after the loading, over the menu already open** *(user)*. It costs the company logo's overlap with
  the content's reading, 2.6 s on a large mod list.
- **A weight is a share of the bar, not a forecast.** A first start spends minutes in steps a warm one passes at once,
  and which it is, is not known when the bar starts. Refused: weights learned from the last start, wrong exactly when it
  matters, after a mod is added.
- **A cell change ends with nothing left to wait for** *(user)* (`Scene::awaitChangedWorld`): the world the renderer
  shows and the tiles actors walk on are waited for in the change's own load. Refused: the navigator's wait a frame
  later, which put a loading screen after a new game's video. Telling the navigator of the scene costs a crossing time,
  so a crossing tells it no more often than it did.
- **The cell preloader does not read navmesh tiles ahead** *(user)*. No crossing waited for them
  (`.notes/research/2027-01-01-what-a-start-and-a-crossing-wait-for.md`): what a crossing brings is a cell away, and the
  wait asks for half a cell round the player.
- **Every placed object is read once and kept in one table** *(user)* (`ESM::CellReferences`): the cells in play, a
  save, the navigation mesh, the distance and the counts all read it. Each opened the files again before, by a
  rule of its own for which mod wins. The rule is play's: the last file to write an object decides it, and a moved one
  stands where the last move put it. What few objects carry stands apart, and equal sets of it once, as
  [data-oriented design](https://tweedegolf.nl/en/blog/88/data-oriented-design/) has it.
- **The land stays on disk.** A session walks a small part of it, and each cell of it is one short read, so holding it
  all would mean more reading, not less.
- **The grass has a reading of its own** (`GroundcoverStore`): it thins the plants in the order the files give them,
  before a later file overrides one, so a table already resolved is no use to it.
- **A content file is read through a window, not mapped.** A mapped file that shrinks kills the process.
- **A save builds the cells it holds an object of, and no others** *(user)* (`WorldModel::readCellState`). Those are
  still built at the load: followers, scripts and Lua look objects up by number, and one missed would lose a player's
  item without a word.
- **A save is read to its end before the running game is cleared** (`MWState::openSave`), so one cut short costs the
  player nothing.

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
- **The navigator** builds or reads the tiles about the player; **the `navmesh` hands** build the world's on the loading
  screen.
- **The chunk supply** makes and frees the arena's device memory; **the memory arbiter** ticks the caches' budget.
- **The kernel compile** builds the full tuple before the first frame, then the other tuples while the game runs; a
  harness run waits for every tuple, so no frame changes kernel. **The other tuples compile at idle priority**, as a
  frame that wants one draws with the full tuple meanwhile. They would else take CPUs from the content's preparation and
  from the frames (`.notes/research/2027-01-01-threads-and-files-of-a-start.md`).
- **One-shot batches** (`ThreadSystem::runInParallel`) join their hands before they return.

**One object starts every thread, and `main` owns it** (`Threads::ThreadSystem`). It is handed down by constructors, and
so is the harness's own and each test's. It gives the one place to count, limit and measure threads from. Refused: a
global, which is easier to add and hides who uses it, and of which two tests could not have one each.

- **There are two ways to start, because there are two kinds.** A thread that waits costs no CPU, and its owner needs it
  to itself (`start`). Hands that compute compete with all the others, so their number is the system's to say
  (`startCrew`, `runInParallel`). Bevy parts its
  [IO and compute pools](https://github.com/bevyengine/bevy/blob/main/crates/bevy_app/src/task_pool_plugin.rs) for the
  same reason.
- **No caller names a number of hands.** It says `Every`, `AllButOne` or `Half`. A count the player sets is started one
  by one: the physics, the work queue, the navigator.
- **The lint holds it, over upstream's code too**: `.clang-tidy` refuses a thread started past the system, and a system
  made outside a program's `main.cpp`, a test or a bench. The crash catcher keeps threads of its own, as it works while
  the process dies. The threads of the driver, SDL, OpenAL and FFmpeg can only be counted from outside.
- **Crews that overlap do not take turns on the CPUs.** The overlap costs about 0.14 s of a first start, and a priority
  wins it back (`.notes/research/2027-01-01-threads-and-files-of-a-start.md`). Turns would need every hand to give up
  its CPU before it waits for another, or a start can hang.
- **No shared pool for computing yet.** It would replace five owners' queues, each with an order and a memory bound of
  its own. It is worth proposing once measurements show that the crews get in each other's way.
- **Nothing outlives what started it**: an owner asks all the threads of a crew to stop before it joins any, and the
  system asserts as it goes that every thread has ended.
- **Every lock is a named one** *(user)*, upstream's too: a `Mutex` of `components/common/locking`, beside the data it
  guards. The name says in a report which lock is meant, and one class of locks is the one place to measure them from.
  The lint refuses the standard's and OpenThreads' own, but in the crash catcher, the platform layer and the launcher.
- **A wait says what it waits for.** The system may wake a wait for no reason, so `Condition::wait` takes the question
  and asks it again. Refused: `std::condition_variable_any` for all of them, which takes any lock but
  [may be slower](https://en.cppreference.com/w/cpp/thread/condition_variable_any); it stays where a stop token ends
  the wait, which it alone can do.

`OwnedBy` asserts which thread owns a member. A worker that throws ends the process where it threw; a job
carries an expected failure to the thread that waits for it.

## Files

**One object opens every file, and `main` owns it** (`Disk::FileSystem`), handed down as the threads' is. Whoever holds
it may reach the disk, and no one else. It is the one place to measure or order what a start reads.

- **A plain class over `components/platform`, and no interface**: there is one implementation. Unreal's file layer is an
  interface to [chain wrappers](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FPlatformFileManager)
  that log and measure; this class is ours, and can do both itself.
- **A call answers with a result and never throws.** A file that is missing or will not open is an everyday case, and
  the caller alone knows whether it ends the run.
- **What a folder holds is listed whole before anything acts on it**, and each entry says what it is, and apart from
  that whether it is a link, a junction on Windows among them. A store deletes folders and must not follow a link out of
  its own.
- **A file is read whole and written whole** (`readWhole`, `writeWhole`): a temporary renamed over the target, synced
  for what a person keeps. What grows by the line, as a log does, is written at its end (`openToAppend`).
- **A file that stands and will not be read is not written over.** Settings and storages that start empty for it would
  else take the player's with them at the next save.
- **The land store holds each content file with land open and lends it** (`Store<ESM::Land>::fileOf`). Opened by name
  for each cell, one file was opened thousands of times in a start. Refused: a share of the file in each land record,
  whose content file's index already names it. The files open at once then grow with the content, as the archives' do,
  so a process starts by [raising its limit to the system's](https://0pointer.net/blog/file-descriptor-limits.html)
  (`Platform::init`): most systems start a program with 1024.
- **A question about a name alone stays the standard's**, as the current folder's or whether two paths are one file.
- **Reads are not put in one line.** That helps a hard disk, where switching between readers
  [costs seeks](https://www.cs.rochester.edu/~kshen/papers/eurosys2007.pdf), and would slow an SSD, which serves many at
  once. It belongs in `FileSystem`, by the kind of disk, and measured.
- **The lint holds it, over upstream's code too**: `.clang-tidy` refuses the standard's streams and folders, SDL's and
  OpenSceneGraph's opening by name, and the platform layer's own calls, and a `FileSystem` made outside a program's
  `main.cpp`, a test or a bench. The library graph cannot, as the platform layer's files and the rest of it use each
  other. Let through are the crash catcher and the log's set-up, which work before the object stands, and the programs
  beside the game. The writer of BSA archives writes in place, for the tests alone. What the driver, SDL, OpenAL,
  FFmpeg and the libraries in `extern/` open can only be counted from outside.

## Contracts

A contract every caller in the tree keeps is an assert: the order of the steps (`Stepped`, the phase machine),
which thread owns what, that every hold and slot is counted. Data the world supplies never is. Configuration the
renderer cannot run with throws `Crash::InputError`; a machine that cannot run the backend throws `Rtx::Unsupported`,
naming what is missing; a device that refuses throws `Rtx::DeviceError`. A lost device or a wait that never ends crashes
where it was found, so the report shows it.

- **A hang's dump is taken by the monitor from outside the game**, as Crashpad's `generate_dump` and Firefox's
  `HangMonitorParent`. Refused: the game dumping itself; a thread the monitor starts in the game, which waited on a
  loader lock the stall could hold.
- **Every wait between the game and its monitor ends when the other side is gone**, with a last-resort bound.
- **The monitor holds the game by what no other process is handed** (`Platform::ProcessHold`): a pidfd, a handle on
  Windows, and on a Linux below 5.3 the id and the start time.
- **A run under a tool that holds the game up names its own hang limit** *(user)* (`--hang-seconds`). Refused: a pause
  over the start, which hides a real hang for a tool's sake.
- **The crash notes are a leaf library** (`openmw-crash-notes`): every error the renderer throws carries the thread's
  note, since by the fatal box it has unwound.
- **The log's listener is assigned under the log's own lock** *(user)*, which every reader of it already holds (Core
  Guidelines CP.2).
