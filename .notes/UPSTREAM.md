# Upstream changes

The fork's changes to upstream code that stay, each approved by the user, with its reason. A change to upstream code
that is not here is held to `AGENTS.md`'s first rule: proposed, made only on the user's explicit yes, then added here.

Unless an item names another, its cost is a conflict with an upstream edit to the lines it names. `upstream.yml` keeps
deleted every path `.github/kept-deleted.txt` lists, so an upstream edit to one holds no merge. A file deleted here
that the list leaves out, as one whose content moved into the fork's own file, is a conflict when upstream edits it,
so that the edit is carried over by hand.

**The seam**, `MWRender::Renderer`, which both renderers stand behind, so the game owns no OpenSceneGraph viewer. A
conflict here resolves by keeping the seam:

- `OMW::Engine` loses `createWindow`, its `osgViewer::Viewer`, `Stereo::Manager`, `Resource::Profiler`, the
  `StatsHandler` and `OPENMW_OSG_STATS_FILE`: the renderer owns the window and its frame, and takes the content to
  prepare through `Renderer::prepareContent`. Upstream's `StartupScreen`, the logo the viewer draws while the archives
  register, goes with the viewer, and its files with it (`files/logo/`, `files/shaders/compatibility/logo.vert` and
  `files/shaders/compatibility/logo.frag`, kept deleted).
- `MWWorld::World::init`, `RenderingManager` and `MWGui::WindowManager` take the `Renderer`; `SDLUtil::InputWrapper`
  takes a `SDLUtil::GraphicsListener` (`MWInput::RendererKeys`), so a key whose request the renderer declines (F3, F4)
  is told to the player.
- `CharacterPreview`, `LocalMap` and `GlobalMap` stand on the renderer's `OffscreenView` and `MapOverlay`; the
  post-processor's exterior flag comes from `GlWorld`.
- `Renderer::support`, asked where the console, Lua and F2 would toggle what does nothing under the renderer, and Lua's
  shader reloads asking the renderer, which answers its refusal (`Renderer::reloadShaders`, `setLiveShaderReload` in
  `debugbindings.cpp`, the user's yes, 2026-11-20); a script's post-processing shader under a renderer that declines
  the chain loads by name and draws nothing, where it stopped at the null post-processor, and the chain lists empty
  (`RenderSupport::declinedSetting`; `load` and `getChain` in `postprocessingbindings.cpp`).
- MyGUI's backend behind `MyGUIPlatform::GuiRenderManager` (`components/myguiplatform`), which `myguirtx` implements
  beside OSG's, and `VideoWidget`'s texture through `MyGUIPlatform::shareTexture` (`videowidget.cpp`).

**The rasterizer's picture**, each moved where the ray tracer needed it and upstream's was wrong:

- the optimizer merges in child order, not address order;
- an exterior map tile keeps its land where the quad tree did not build the chunk yet;
- both renderers draw at `[Video] resolution x/y`, shown scaled into the window (`Misc::Presentation`), so the GUI, the
  projection, the pointer and Lua read one size; an upstream settings file's window size moves to the window on the
  first start. `Settings::Manager::load` runs that migration on every config dir's `settings.cfg`, each read into a map
  of its own before it is laid over the defaults, and not on the last alone: the harness reads the player's file as a
  layer ahead of its run's own, and refused a released build's `[RTX] upscale = off` there.

**One rule both renderers read**, moved out of the rasterizer's code into a header or a helper:

- the cloud shell's and the star dome's fade (`components/sky/vertexrules.hpp`, read by `ModVertexAlphaVisitor`); the
  sky's clocks (time of day, cloud scroll, star roll) in `components/sky`, with `SkyManager` split from `Precipitation`;
  the moon's phase continuous in game time (`MWWorld::MoonModel::phaseEighths`), which the ray tracer draws down to the
  horizon;
- the ripple's and the sea's rules (`ripplerules.hpp`: `isWading`, `strikesWater`; `searules.hpp`), which
  `RippleSimulation` reads in place of its emission lines (`ripplesimulation.cpp`);
- the grass's density (`DensityCalculator` in `groundcoverdensity.hpp`, out of `groundcover.cpp`);
- the auto normal and specular maps (`components/shader/automaps`, `Shader::AutoMapRules`, `setAutoMaps` in place of the
  five pattern setters, read by `Shader::attachAutoMaps` and the shader visitor `getTemplate` runs), which also fixes
  upstream's: in `recreateShaders` the specular map took the normal map's unit, and unit 7, which holds the tangents,
  stood in for unit 0's coordinates;
- the reference walk `ObjectPaging` hands the ray tracer (`visitESM3References`, `visitESM4References` into a sink,
  `Terrain::RefKinds`, `Terrain::PagedCellRef`), filtered by what each renderer takes (`typeFilter`);
- the terrain storage's making (`makeTerrainStorage` in `terrainsettings.hpp`), which `RenderingManager`'s constructor
  calls in place of the eight lines that read `[Shaders]`' five map settings into `TerrainStorage`'s constructor: the
  content's preparation asks its ground layers of a storage made by the same call, where it read the five settings a
  second time and could name other maps than the game's ground (the user's yes, 2026-12-06).

**What the ray tracer reads of the game**, each an accessor, a stamp or a hook on state upstream already keeps:

- `Terrain::World::getActiveGrid`; `LightController`'s type and colour; `LightSource`'s controller, source radius and
  const light; `RigGeometry`'s skeleton, influences, bones, skin matrix and `hasSkeleton`; `Skeleton::markReached`;
  `PaintedTexture`, `ImageRegion` and `OffscreenFraming`; `Animation`'s glow fade and the glow light's radius;
  `World::getStormDirection`; the projection offset beside the projection; `Precipitation::isShown` and its occlusion
  setting; and the terrain's height solved in double, so both grounds agree on every OSG build.
- Stamps: `SceneUtil::StableIdentity` on every cell and reference root (`Objects::cellRootOf`), so the mirror tells
  roots apart without addresses; `SceneUtil::LampBody` on a light's group, so a lamp's model adds no glow its light
  already delivers and its shadows open to what glows in it; `SceneUtil::EmbeddedImage` on an image a NIF carries
  inside it, which has no file to key by.
- `SceneUtil::StateSetUpdater::getGeneration`, which `reset` bumps, so the mirror's copy of a glow follows a reset.
- `SceneUtil::GlowUpdater::getTextures` and `getTexUnit`, and `NifOsg::FlipController::getTexSlot` beside its
  `getTextures` (the user's yes, 2026-12-04): the mirror holds every frame a flipbook turns ahead of its turn
  (`docs/architecture.md`, "A flipbook's every frame stands with its material"), which takes the list and the unit it
  is written to.
- The pose hook in `RenderingManager`'s intersection visitor (`Renderer::poseForIntersection`): the ray tracer culls no
  world, so the crosshair met every actor in its bind pose.
- `LocalMap::requestMap` asks again for a tile the renderer gave up (`OffscreenView::isAbandoned`).
- The visibility gates (`MWScript::VisibilityGates` and what feeds them): without them distance stands scripted stages
  the game keeps down.
- `~Engine` joins the Lua worker first and drops the world before the script manager: a frame the ray tracer left on
  purpose left the worker in its update, and the cell reader marks gates through the script manager.
- One step the histories must hear: a reference moved with its physics placed outright is a jump (`World::moveObject`,
  `notifyJumped`), and the clock moved a quarter of an hour past the frame's step is a cut (`MWWorld::HourWatch`, whose
  `sStepPastHours` was approved 2026-12-02 for GitHub #87: a script passing a minute cut on every write; once a frame where the
  weather updates). A rest or a wait is a cut (`RenderingManager::notifyTimeJumped`) where `World::advanceTime` told it
  as a change of worldspace, and a teleport is one beside the weather's (`World::updateWeather`, `notifyCut`).
- `OMW::Engine::go`'s loop paced by `Renderer::openFrame`, which holds the frame to the limit and answers the step the
  wall measured, where the viewer and the engine's own limiter paced it.
- `MWWorld::WeatherManager` settles a `MWRender::SkyState` (`getSkyState`) that both renderers read, where it set each
  value on the rasterizer's sky.
- `MWGui::LoadingScreen` draws through `Renderer::renderLoadingFrame`, without the viewer's event, update and rendering
  traversals or the incremental compile's per-frame limits it saved and restored.
- `SceneUtil::LightSource`'s copy constructor copies the source radius and takes the copy's own controller out of its
  cloned callback chain.
- `components/platform/platform.hpp` says of `init` that it tunes the heap too, on both systems (2026-12-24).
- `components/CMakeLists.txt` builds the platform's files for Windows and POSIX alone, and upstream's
  `components/platform/filestdio.cpp`, for any other system, is deleted: built by no target, it defined the `read`,
  `seek` and `tell` that `file.hpp` declares no more, and no `readAt`. Cost: a conflict where upstream edits the
  file, resolved by leaving it deleted.
- The loading screen's preparation (`Rtx::ContentPreparation` in `Renderer::prepareContent`):
  `ESMTerrain::Storage::getLayerInfo` public and `Store<ESM::LandTexture>`'s `begin` and `end`
  (`MWRender::contentLayers`), the `PreparingContent` label in six languages, and a note above it
  (`Loading::Listener::setNote`, `PreparingContentNote`): a cold start with a large mod list waits minutes there.
- `Resource::SceneManager::setModelPrograms` (`ModelPrograms::Omitted`), so a renderer that compiles no GLSL loads
  models without programs; `SceneManager::letGo` and `GenericResourceManager::removeFromCache`, so the preparation lets
  go of a model, its NIF, its images and their shared state as the last job reading them ends.
- `components/settings` naming the core's `Upscale` and `MAX_BOUNCE_RAYS`, which `[RTX]` stores and sanitizes.
- The world's wholeness, asked where the cells change (the user's yes, 2026-11-20): `Scene::update` after the grid
  change a walk requested (`WorldChange::Crossing`), `Scene::changeToExteriorCell` after its grid change and its
  `changePlayerCell`, and `Scene::changeToInteriorCell` before it fades in (`WorldChange::Cut`), each through
  `RenderingManager::standWhole` to `Renderer::standWhole`, empty for the rasterizer: the ray tracer stands its world
  apart from the graph, and nothing pops in after a change only where it waits for it there. The wait names the cell
  the change arrived in, its frame's place is described from that cell (`FrameDescriber::describeStill`) and never
  from the scene's, and it asserts the scene stands in it: asked before `changePlayerCell`, a first load or a door out
  described the cell left, a room or none, and stood no exterior cell before the first frame. Each hands where the
  change stands as a `Misc::WorldPosition`, wrapping its record's floats as `moveObject`'s callers do.

**How content is loaded** (`docs/architecture.md`, "Loading"), kept in the fork rather than offered upstream; a merge
that touches `components/resource`, `bsa`, `files` or `platform/file*` resolves against it:

- The caches of what is read from files are a class of the fork's own (`Resource::BudgetedObjectCache`, the user's yes,
  2026-11-20), beside upstream's `GenericObjectCache`, upstream's text again but for what the lints ask (`#pragma once`, two notes, the scoped lock, an `auto`) and the formatter's;
  `GenericResourceManager` and `ResourceManager` take the cache's type, `BudgetedResourceManager` and
  `BudgetedNodeResourceManager` naming the budgeted ones. Cost: a conflict with an edit to the managers' bases.
- One load a key in flight (`BudgetedObjectCache::getOrLoad`), which `SceneManager::getTemplate`, `NifFileManager::get`,
  `ImageManager::getImage`, `KeyframeManager::get` and `BulletShapeManager::getShape` load through, each load a private
  function; `CacheStats` counts loads, waits and reloads. Two threads that missed one model both loaded it. Its test of
  a throwing load holds the loader's catch until the waiter is joined, since the exception both share is freed through
  a count in libstdc++, which ThreadSanitizer cannot see.
- `ConstrainedFileStreamBuf::xsgetn` reads a request no smaller than its buffer straight into the caller's memory: one
  read and one copy in place of 2,731 reads of 8 KiB for a 22 MiB image. Cost: a conflict with an edit to the stream
  buffer, already the fork's. Approved with item 12 of the tree and content memory plan (2026-11-17).
- An archive opened once and read by position (`Platform::File::readAt`): `Bsa::BSAFile` holds a `Files::SharedFile`,
  and each entry's `ConstrainedFileStreamBuf` keeps its own position, where each entry opened the archive again (18,082
  opens of `Morrowind.bsa` in 75 s); POSIX `pread`, Windows `ReadFile` at an `OVERLAPPED`'s offset, the file shared for
  writing and deletion; read on from a short count, and a failure answered as a `Result`, which the stream throws.
  Cost: a conflict with an edit to the stream buffer, `BSAFile::open` and `close`, or where the four archive kinds open
  an entry's stream.
- `Platform::File::open` and `size` throw `std::system_error` on Windows as on POSIX, the code `GetLastError`'s in the
  system's category, where they threw `std::runtime_error` with the number in its text: one failure on either system,
  which `ContentStore::Store::openFile` catches as that, and a log that says the error in words. Cost: a conflict with
  an edit to those two throws. The user's yes, 2026-12-06.
- The caches kept by a byte budget in one least-recently-used order (`Resource::CacheBudget`, owned by `ResourceSystem`)
  in place of `cache expiry delay`; each load states its bytes (`Resource::Loaded`), and `navmeshtool` and
  `bulletobjecttool` hand a budget with no bound, as upstream's delay there was never applied. A run may hold it under a limit (`CacheBudget::limit`, the harness's
  `--cache-budget`), so the desk loads as a machine short of memory does. Cost: also a conflict with an edit to the
  managers' constructors, `ResourceSystem`'s, or the physics system's shape manager. The budget is derived once a
  second by `Resource::MemoryArbiter`, which `ResourceSystem` owns and ticks on a thread of its own, from one reading of
  the system and the heap, whose free memory the system counts as the process's; `ResourceSystem::updateCache` and the
  preloader's `UpdateCacheItem` are upstream's text again (the user's yes, 2026-11-20), the tick off the preloader's
  queue. On a unified device the caches leave the device the room it claims (`CacheBudget::yieldTo`), told by the
  arbiter's tick. An eviction keeps its value until the arbiter's tick destroys it (`BudgetedCache::destroyEvicted`), so an
  inserting thread, the frame's among them, destroys nothing; and `BudgetedObjectCache::update` stamps the cache in runs of
  256 entries, the lock let go between them. Approved with item 10 of the tree and content memory plan (2026-11-17).
  The arbiter owns its sampler (`Resource::SystemSampler`), which `ResourceSystem`'s constructor hands the system's
  two readings and ticks once before any thread is made; the arbiter's loop is the wait (`Platform::sleepUnlessStopped`) and
  the tick. Approved with the renderer review's plan (2026-12-01), the wait with the fork review's (2026-12-24).
- `Nif::Reader::parse` reads no file whole for a hash before it parses it (`Files::getHash`), and `Reader::mHash`,
  the reference it wrote the hash through, goes: every model was read twice for a value no code compares.
  `NIFFile::mHash` stands as upstream declares it and is never written, so a NIF's `BulletShape::mFileHash` and its
  root's `fileHash` are empty, which `bulletobjecttool` and `navmeshtool` log. The ray tracer marks a model's root
  by its path instead (`Misc::OsgUserValues::sFilePath`). Cost: a conflict with an edit to those lines of `parse`.
  Approved with the renderer review's plan (2026-12-01). `Resource::load` reads no COLLADA or OSG model whole for
  the same hash either, nor sets `fileHash` on its root (approved 2026-12-01): the hash's one reader was upstream's
  navmesh database, which the fork replaced with tiles keyed on their triangles. What carries the hash stays as
  upstream declares it and carries nothing, `NIFFile::mHash`, `BulletShape::mFileHash`, the `fileHash` user value,
  `Files::getHash` and the tests that set it, since upstream still fills it and every merge would bring it back.
  Cost: a conflict with an edit to those two places of `load`.
- `Platform::File::open` opens with `O_CLOEXEC`, an archive being held open for the session; `size` is one
  `fstat`, where it sought to the end and back through a handle other threads read by position; and `read`,
  `seek`, `tell` and `SeekType`, which nothing calls since an archive is read by position, are gone from the
  header and from both systems' files. `NavMeshTilesCache::Item::mUseCount` is a plain integer, every count of
  it being under the cache's lock. Cost: a conflict with an edit to those functions, and an upstream caller of
  the three needs them back. Approved with the renderer review's plan (2026-12-01).
- `CellPreloader::preload` skips a cell while the caches stand past their budget with everything in use, counted as
  `CellPreloader Skipped`: a preload is a guess, and past the budget it holds memory the frame needs. `Scene::preloadTeleportDoorDestinations` asks the same
  (`CellPreloader::admitsPreload`) only before `findCell` loads a door's destination, which a skipped preload had
  loaded all the same; a destination found already goes on to `preloadCellWithSurroundings`, as upstream's loop
  sends it, where `preload` stamps each of its nine and asks the budget for those not preloaded. Stamped alone, a
  destination kept its place while its eight neighbours expired around it, so `CellPreloader::refreshPreloaded`
  is gone and the stamp is `preload`'s own lines again. Cost: a conflict with an edit to that loop. Approved with
  item 10 of the tree and content memory plan (2026-11-17), and the stamp with the renderer review's plan
  (2026-12-01).
- `CellPreloader` takes the renderer and its work item tells it each model it loaded, on the preload worker
  (`MWRender::Renderer::notePreloaded`), a call a renderer that reads a model's textures as it draws it answers with
  nothing: the ray tracer holds a frame until what the game stands for itself stands, and the textures of a cell's
  objects were first known as the game inserted them, so a crossing into a cell of 170 such files held the
  handheld's frame 90 to 220 ms. The game's own preloader loads those models a second ahead. Refused: the model list
  handed back on the main thread, under which the fork's reader loaded each model a second time beside the worker.
  Cost: a conflict with an edit to the work item's loop or to `CellPreloader`'s constructor and the line of
  `Scene`'s that makes it. Approved 2026-12-02.
- `CellPreloader::isTerrainLoaded` reads the delay the resource system was made with and last set
  (`ResourceSystem::getExpiryDelay`), where it read the scene manager's: a budgeted manager is made with none, so
  the terrain read as never loaded and every exterior crossing of a played session preloaded it again. Cost: a
  conflict with an edit to that line or to `ResourceSystem`'s constructor and `setExpiryDelay`. Approved with the
  renderer review's plan (2026-11-20).
- A model's texture holds the file's header and not its texels where the renderer reads texels itself
  (`ImageManager::getModelImage` in place of `getImage` in the NIF loader's `getTextureImage`, `attachAutoMaps` and the
  scene manager's image reader; `Resource::ModelImages::Headers`, `Resource::ImageHeader`, `Resource::texelsOf`,
  `releaseTexels`): cached models held 7.6 GiB of texels under the PBR replacers while the device held 2.2.
  `ImageManager::setModelImages` takes a `Resource::HeaderDeriver` with the `Headers` mode, which `getModelImage` asks
  first for a header it knows of the file unread, and otherwise hands the texels it read, the header made carrying
  what the deriver made of them, so the renderer keys a file and learns its facts where it reads it, never reads it
  again for either, and reads none of a file whose record stands; the headers are a `BudgetedObjectCache` under a
  budget of their own nothing passes, so loaders that meet a file at once derive it once (`getOrLoad`). Cost: the fork's own lines in upstream's
  file. Approved with item 12 of the tree and content memory plan (2026-11-17).
- The check `SceneUtil::addLight` marks a light source empty by is a function by name, `SceneUtil::isEmptyOfBody`
  (`components/sceneutil/lightutil.{hpp,cpp}`), which `addLight` calls and the cell reader calls on a lamp's
  template: a lamp the ring stands before its cell loads is then the kind the game's graph makes it, one rule and
  not two (`docs/architecture.md`, "A lamp with no body is not seen in the air"). Cost: one declaration and a hunk of
  `addLight` to merge around. Approved 2026-12-04.
- The textures the game hangs on a model at run time are a model's textures as well: `getModelImage` in place of
  `getImage` in `SceneUtil::addEnchantedGlow` and `MWRender::overrideTexture`, and `SceneUtil::getGlowTextureNames`,
  the glow's sheet names for the loading screen's preparation to read. Asked as images, the 32 sheets and an effect's
  particle texture held their texels, stood outside the source index, and were read on the game's thread where first
  hung and again at a cast after the texture hands let go of the same file
  (`docs/research/2026-12-04-flipbook-frames-and-the-preparation.md`). No change under the rasterizer, where the two
  calls are one. Cost: one word at each of two sites and one accessor to merge around. Approved 2026-12-04.
- A model is handed to the renderer where it is loaded (`SceneManager::setModelDeriver`, `Resource::ModelDeriver`),
  once a template on its loader's thread before any other thread sees it, as the image manager hands each image
  read, so the renderer keeps each geometry's fold on it and no reader asks the store for one; what a deriver keeps
  among a geometry's user objects is counted in the template's bytes (`Resource::HeldBytes`, which the object
  implements, and `templateBytes` in `resource/entrybytes.hpp`). Cost: some twenty lines in
  `scenemanager.{hpp,cpp}`, a conflict with an edit to `loadTemplate`'s end. Approved with the renderer review's
  plan (2026-11-20).
- What a load states of its entry is counted in a file of the fork's own (`resource/entrybytes.{hpp,cpp}`, the user's
  decision, 2026-12-04), which the four loads call in a line each: the template's walk left `scenemanager.cpp` and the
  shape's `bulletshapemanager.cpp`, and the NIF files' and the keyframes' loads state what was parsed in place of
  their files' bytes. It reads `Nif::NIFFile::mRecords`, `SceneUtil::RigGeometry::getInfluenceData` and
  `SceneUtil::CompositeStateSetUpdater`'s controllers. Cost: a conflict with a change to those types, none with an
  edit to a manager but at its load's last lines.
- What holds animation keys states them (`Resource::HeldBytes` in the fork's `resource/heldbytes.hpp`, the user's
  yes, 2026-12-04), so a template counts the key lists its controllers share with its NIF file and a keyframe entry
  asks its controllers in place of the file's records: `NifOsg::ValueInterpolator::getKeyBytes`, the interface as a
  base and a `getHeldBytes` on `NifOsg`'s `KeyframeController`, `GeomMorpherController`, `UVController`,
  `VisController`, `RollController`, `AlphaController`, `MaterialColorController`, `FlipController`,
  `PathController` and `ParticleColorAffector`, and on `SceneUtil::OsgAnimationController`, which states its tracks
  through the fork's `Resource::trackBytes` and its emulated animations' names through `Resource::textBytes`
  (the user's yes, 2026-12-04). Cost: some 110 lines in `nifosg/controller.{hpp,cpp}`, 22 in
  `sceneutil/osgacontroller.{hpp,cpp}` and 4 in `nifosg/particle.hpp`; a conflict where upstream edits one of
  those classes' base lists, and a controller upstream adds states no keys until it is given the interface.
- `NifOsg::Emitter` states its targets and its placer, shooter and counter, which no interface of
  `osgParticle::Emitter` reaches (`Resource::HeldBytes` as a base and a `getHeldBytes`, the user's yes, 2026-12-04),
  and `NifOsg::UVController::getHeldBytes` its set of texture units, a node a unit (`Resource::treeNodeBytes`, the
  same yes). Cost: 3 lines in `nifosg/particle.hpp`, 6 in `particle.cpp` and 3 in `controller.cpp`; a conflict where
  upstream edits the emitter's base list or its constructors' end, and a part upstream gives the emitter is not
  stated until `getHeldBytes` names it.
- The torch search of `MWMechanics::Actors::updateEquippedLight` is a loop of its own in place of `std::find_if`
  (the user's yes, 2026-12-04): libstdc++ 15 asks for its loop unrolled, Clang cannot where the inventory iterator's
  step may throw, and the release link warned of it, where no switch names the warning
  (`docs/research/2026-12-04-unroll-warning-at-the-release-link.md`). Cost: ten lines in `mwmechanics/actors.cpp`, a
  conflict with an upstream edit to the search; an edit made for the toolchain, to be undone when LLVM's
  [#157666](https://github.com/llvm/llvm-project/issues/157666) is.
- `SceneUtil::RigGeometry` and `MorphGeometry` make the two geometries they pose into at their first cull
  (`makePoseGeometries`), not where they are given their source, and `accept(osg::PrimitiveFunctor&)` reads the
  source until then (the user's yes, 2026-12-04): a template and an instance the ray tracer skins on the device
  each held two copies of the source's vertices, normals and tangents for nothing, which upstream's own note on
  `RigGeometry` listed. A rig's source tangents are found where the source is set. Cost: some 30 lines in
  `riggeometry.{hpp,cpp}` and 12 in `morphgeometry.{hpp,cpp}`, a conflict with an upstream edit to
  `setSourceGeometry`, the head of `cull` or `updateBounds`; an instance's first pose allocates, the rasterizer's at
  its first draw and the ray tracer's where a ray of the game's first reaches it.
- `VFS::File::getStat` and `VFS::Manager::getStat` (`VFS::FileStat`, the user's yes, 2026-12-01): a file's size and
  both its times through `Platform::statOf`, an archive entry's with its offset and its size in the archive, which a
  content file's stamp is made of (`MWRender::VfsStamps`). By its archive's name and the time it was written alone, a
  file replaced with that time kept answered the record of the file before it, and with the record its content key.
  The virtual has a body, a file that states no more answering the time it was written alone, so upstream's other
  files stand as they are. Cost: a conflict with an edit to `VFS::File`, `FileSystemArchiveFile`, `BsaArchiveFile` or
  `VFS::Manager`'s accessors.
- The navigator's tile cache under the caches' byte budget (`DetourNavigator::NavMeshTilesCache` a
  `Resource::BudgetedCache`, the budget handed down from `makeNavigator`), and `[Navigator] max nav mesh tiles cache
  size` gone with its default: a fixed 256 MiB, full on every tour, outside the budget every other cache yields to. Its
  tests hold the budget's semantics: a tile past the budget is handed over and kept while used. Cost: a conflict with
  an edit to `navmeshtilescache.{hpp,cpp}`, the navigator's constructors, or the setting. Approved with item 10 of the
  tree and content memory plan (2026-11-17).
- `GenericResourceManager::mExpiryDelay` an atomic (the user's yes, 2026-11-20): `Scene::testExteriorCells` and
  `testInteriorCells` set it on the main thread while the cell preloader's worker reads it in `updateCache`, a race
  ThreadSanitizer met and upstream's master still has.
- `NavMeshTilesCache::releaseItem` lowers a tile's use count under the cache's lock, where it lowered it before taking
  it: a `get` between the two found the tile at nought among the busy and raised it, and the release then filed a tile
  in use among the free, where upstream's size limit and the fork's budget both evict. A fix upstream could take.
  Approved with the renderer review's plan (2026-11-20).
- The navigator's tile cache keyed on the tile store's key (`NavMeshTilesCache::get` and `set` take a
  `ContentStore::Key`, and `RecastMeshData` is gone): a kept tile held a copy of the recast mesh it was made from as
  its key, 55 to 61% of its bytes, and a lookup compared whole meshes
  (`docs/research/2026-12-03-navigator-tiles-and-the-budget.md`). The keys stand in a tree as upstream's did, by
  the order `ContentStore::Key` gained for it. A job's key is made once, in `processInitialJob` on the updater's
  worker, where the store's reader made it on its own thread for the jobs it was handed; `TileStoreReader` takes no
  settings and is made in the updater's initializer. `navigator.hpp` includes `agentbounds.hpp` in place of its
  forward declaration: `getNavMeshes` returns a map of them, and its callers had the type through the cache's
  header alone; `asyncnavmeshupdater.hpp` includes `<map>` and `<vector>`, which it had the same way. The cache's
  tests and its benchmark are on keys. Cost: a conflict with an edit to `navmeshtilescache.{hpp,cpp}`, their tests
  and benchmark, `processInitialJob`, `TileStoreReader` or the two headers' includes. The user's yes, 2026-12-03.
- The navigator's tile cache joins the budget to yield first (`Resource::EvictionTurn::First` at its `join`): a tile
  nothing uses goes before any other cache's entry (`docs/architecture.md`). One line of `navmeshtilescache.cpp`
  and a test beside its others. The user's yes, 2026-12-03.
- The navigator's tiles in the content store (`DetourNavigator::NavMeshTileStore`) in place of its SQLite database,
  which leaves the build: one store for what the fork derives from the content, shared across profiles, its key
  versioned (`DetourNavigatorTileVersionTest`). A tile is keyed on its recast mesh's triangles, so `MeshSource` and
  `ObjectTransform` go, from `ObjectShapes`, `DoorShapes`, `CollisionShape` and `RecastMeshObject` too: a key of file
  and transform read one pose of an animated part back for every pose. `openmw-navmeshtool` loses
  `--remove-unused-tiles` and the vacuum, `[Navigator]` loses `write to navmeshdb` and `max navmeshdb file size`, and
  Recast is the commit `extern/` pins, as the tile version cannot follow a distribution's build. Cost: a conflict with
  every upstream change to the database worker, the input serialization, `openmw-navmeshtool`, the signatures of
  `RecastMesh` and `RecastMeshBuilder::addObject`, `TileCachedRecastMeshManager::makeMesh`, and the navigator's calls in
  `MWWorld::Scene::addObject` and `World::updateNavigatorObject`.
- A tile that holds what moved is never kept (`RecastMesh::holdsMoved`): the mesh manager marks an object added as
  moved or come to rest anywhere else since (`TileCachedRecastMeshManager::settle`), a tile's mesh says whether it
  holds one, and the updater neither asks the store for such a tile, nor keeps it in the cache, nor writes it
  (`docs/architecture.md`). `RecastMesh`'s constructor takes the flag, `RecastMeshBuilder` gains `holdMoved`, and two
  tests stand beside upstream's. Cost: a conflict with an edit to `TileCachedRecastMeshManager::makeMesh`, to
  `RecastMesh`'s constructor, or to the store's branch of `AsyncNavMeshUpdater::processJob`. The user's yes,
  2026-12-05.
- A tile that changed after it was first made is kept as any other (`docs/architecture.md`, "Every other tile is
  kept, one that changed after it was first made too"): `AsyncNavMeshUpdater::processInitialJob` asks the cache and
  the store for a job of `ChangeType::update` and `processJobWithStoreResult` writes what it made, where upstream
  does neither for one. Upstream's test `post_for_update_change_type_should_not_update_cache` is
  `post_for_update_change_type_should_lead_to_cache_hit` and expects the hit. Cost: a conflict with an edit to
  those two conditions or to that test. The user's yes, 2026-12-05.
- The navigator's updater, in eight parts (`docs/architecture.md`, "The navigator's worker serves what a wait stands
  on first", "A navigator job posted while its tile's job is at work is held until that one ends", "A navigator's mesh
  is asked whether it holds a tile, and nothing beside it keeps count", "A wait takes the navigator jobs it stands on
  out of their delay", "A navigator job is of a mesh's tile", "The navigator's delayed jobs are a heap by the time
  each is due", "A navigator tile with no mesh is kept as one"). `AsyncNavMeshUpdater::removeJob` notifies `mDone`,
  and `waitUntilJobsDoneForNotPresentTiles` keeps its 20 ms tick only where it has a progress bar to draw. Upstream's
  `mPresentTiles` is gone with `isAbsentTileTooClose`, its three updates in `markAsEmpty` and
  `handleUpdateNavMeshStatus`, and the latter's `job` parameter: a `Job` says whether its mesh lacked its tile when it
  was queued (`mAbsentTile`), which `post` and `removeJob` ask of the mesh and hand
  `AsyncNavMeshUpdater::queuePostedJob`, and the wait tests the jobs (`isRequired`) and calls the new
  `JobQueue::flush` while it stands. `mPushed`, `mProcessingTiles`, `mLastUpdates` and `JobQueue::mHeld` are keyed by
  the new `MeshTile` where upstream's were by a tuple of agent and tile, `getAgentAndTile` is `getMeshTile`, and
  `lockTile` and `unlockTile` take the job. `JobQueue::mDelayed` is a vector kept as a heap where upstream's was a
  deque, taken from through the new `popDue`. `SpatialJobQueue` keeps a second index of the tiles with a job of a tile
  its mesh lacks and `popAbsentCloserThan`, which `JobQueue::pop` asks before the nearest job with the distance it was
  made with, and `pop` and `update` take a tile out through `take` and `erase`. `post` hands a job whose tile is at
  work to `JobQueue::hold` and `removeJob` queues it; `getNextJob` asserts the lock where upstream pushed the job back
  delayed by `mMinUpdateInterval`. `fillPolyMesh` answers true with no polygon where Recast found no contour, so
  `prepareNavMeshTileData` returns nothing only for a build that failed; the updater's two paths and
  `GenerateNavMeshTile::impl` ask `isEmpty` of the tile before Detour is handed it, mark the tile empty and write it.
  In the tests, upstream's `UnlockOnLoad` moved out of `wait_requires_rebuilt_tile` to the file's namespace for a
  second test. Cost: a conflict with an edit to `SpatialJobQueue`, `JobQueue`, `post`'s loop, `getNextJob`,
  `lockTile`, `unlockTile`, `removeJob`, the wait, `markAsEmpty`, `handleUpdateNavMeshStatus`, the two `process…Job`
  functions, `fillPolyMesh`'s contour test or `GenerateNavMeshTile::impl`, and with any new use of `mPresentTiles` or
  of the agent-and-tile key. The user's yes, 2026-12-05, to each part.
- `copyPolyMesh` and `copyPolyMeshDetail` (`components/detournavigator/recast.cpp`) and the array write and read of
  `Serialization::BinaryWriter` and `BinaryReader` copy by `std::copy_n` where upstream's call `memcpy`: a tile with
  no mesh has no arrays, and `memcpy` is undefined on a null pointer even for no bytes, which the address sanitizer's
  build stops at. Cost: a conflict with an edit to those copies. The user's yes, 2026-12-05.
- The navigator's mesh holds an object where it last rested (`docs/architecture.md`, "The navigator's mesh holds an
  object where it last rested"), in place of upstream's rebuild of a moved object's tiles at the throttle:
  `TileCachedRecastMeshManager::updateObject` only records where an object was told to stand, and a new `settle`,
  which `World::updateNavigator` calls each step through `Navigator::settle` and `NavMeshManager::settle` with the
  time the world ran, moves it there and marks its tiles once it has gone `min update interval` untold.
  `TileCachedRecastMeshManager::makeMesh` builds from the manager's copies, a compound's parts included
  (`ChildRecastMeshObject::getChildren`, `operator==`), so `RecastMeshBuilder`'s own walk of a compound is left to
  its tests. Gone: `CommulativeAabb`, the manager's `reportNavMeshChange` with the updater's call of it, the
  per-object revisions and reports, and upstream's
  `update_changed_multiple_times_object_should_delay_navmesh_change`, whose delay
  `repeated_tile_updates_should_be_delayed` holds on a clock; upstream's tests that tell of a move let it rest
  (`letRest`, `Navigator::settle`), and `settings-default.cfg` says what `min update interval ms` also sets. Cost: a
  conflict with any upstream edit to `TileCachedRecastMeshManager::updateObject`, `makeMesh` or its object data, to
  `RecastMeshObject`, to `AsyncNavMeshUpdater::handleUpdateNavMeshStatus`, to `World::updateNavigator` and its call,
  to the navigator's interface, to that setting's comment, and to the tests named. The user's yes, 2026-12-05.
- The game says at the add whether an object stands where the content placed it (`DetourNavigator::ObjectPlacement`),
  and one that does not is marked as moved from the start: a cell entered again or a save loaded adds a gondola as
  its script left it, and a tile made before the script's next turn was stored under that pose
  (`docs/architecture.md`, "The game says at the add whether an object stands where the content placed it").
  `MWWorld::Scene::addObject` asks `MWWorld::getNavigatorPlacement`, a file of the fork's that upstream's source
  lists name, which reads the reference's pose against its cell reference's and whether a content file made it;
  `Navigator::addObject`'s two overloads, the stub's, `NavMeshManager::addObject` and
  `TileCachedRecastMeshManager::addObject` take it, and upstream's tests and `openmw-navmeshtool` name `Placed` at
  every call. Cost: a conflict with any upstream edit to a call or a signature of those. The user's yes, 2026-12-05.
- `MWWorld::CellRef` marks its position or scale written (`isPlacedAsMade`, set in `setPosition` and `setScale`), and
  `LiveCellRefBase::loadImp` lays a save's reference over the one it replaces through `CellRef::loadedOver`, which
  keeps the mark where the two differ: the game writes a teleported door's pose and every scale into the cell
  reference, which `MWWorld::getNavigatorPlacement` took for the content's (`docs/architecture.md`, "A cell reference
  says whether its pose and scale are the ones it was made with"). Cost: a conflict with any upstream edit to those
  two setters, to `CellRef`'s constructors or to `loadImp`'s first line. The user's yes, 2026-12-05.

**Runs that repeat**: two runs of one seed must draw the same frames (`./omw repeat`), and each of these broke it:

- the wind held on a paused frame (`MWWorld::windSpeedAfter`, called at the three wind sites), as upstream holds the
  thunder: `WeatherManager::update`'s paused step drew from the world's generator, which a save keeps;
- `NifOsg::BoxPlacer` drawing from `Misc::Rng`, as `ParticleShooter` does, in place of `osgParticle::BoxPlacer`, whose
  `rand` NVIDIA's driver also draws from inside `vkQueueSubmit2` (`nifloader.cpp`, `sky.cpp`);
- `SceneUtil::CopyRigVisitor` (`attach.cpp`) adds a skinned part's pieces in the order met, where a `std::set` of
  pointers added them by address (a candidate for upstream);
- the optimizer merges drawables (`LessGeometry`) and groups (`MergeGroupsVisitor`) whose states hold the same
  (`LessStateContent`), not only those sharing one state object, which the shared state cache's history decides;
- `MWWorld::Scene::CellStoreCollection` a `std::vector` in load order, and `World::getActiveCells` with it, where a set
  of pointers unloaded cells in address order (a candidate for upstream);
- the scripts' `math.random` seeded where the harness seeds the world (`LuaUtil::LuaState::seedRandom`).

**What a crash report says**:

- `components/crashcatcher` replaced by a Crashpad monitor process, with the keeper `wrapApplication` forks under an
  AppImage (`Crash::keepImageMounted`), since a monitor outlives the pipe that keeps the image mounted.
- Each log line written in one write with its stamp (`DebugOutputBase::write`), as the monitor appends to the log from
  another process.
- A crash note (`Crash::NoteScope`) at `SceneManager::getTemplate`'s load, `StateManager::loadGame`'s save and records,
  and `Scene::changeCellGrid` and `Scene::changeToInteriorCell`; a model's VFS path on its root
  (`Misc::OsgUserValues::sFilePath`), so a refusal and a note name the file.
- `Debug::wrapApplication`'s fatal error box reads `OPENMW_CRASH_DIALOG` as the crash dialog does, and shows after the
  error is logged: under a harness it waited for a click with nothing in the log.
- `Debug::setupLogging` takes the configured user data folder beside the log's (2026-11-21), and hands the catcher its
  `crashes/` there: the game and the harness alone handed it over, so the launcher's, the wizard's, the editor's and
  the tools' reports went to the default folder whatever the configuration named. Cost: one argument at each program's
  call.
- **The hang watch's limit is a setting** (the user's yes, 2026-12-06): `crash hang seconds` in
  `files/settings-default.cfg`, `mCrashHangSeconds` in `Settings::GeneralCategory`, and `Crash::setHangLimit` after
  `Settings::Manager::load` in `apps/openmw/main.cpp`, so a player on a machine whose loads outlast the default names
  a longer one, or nought to turn the watch off. Cost: a conflict with an upstream edit to those three lines.

**What the harness holds of the game** (`OMW::EngineHost`, which the game alone asks nothing of): a sky between two
weathers for one update (`WeatherManager::holdWeather`), a stated game hour (`holdsGameClock`), a script's message box
logged rather than shown (`showsScriptMessageBoxes`), and a saves folder of the run's own (`getSavesFolder`). And the
test support (`components/testing/util.hpp`, `apps/components_tests/main.cpp`): death tests in the `threadsafe` style
for ThreadSanitizer, a run's folder keyed on the process too, each test's folder emptied at its start (`FreshTestDirs`),
and upstream's two Lua storage tests writing there.

**The interface**:

- The `[RTX]` settings pages and their translations; the settings window and the launcher offer only what the ray tracer
  honours (`RtxSupportTest`), the rasterizer's pages removed with their strings and Distant Land made Distant Objects.
  The keys stay in `settings-default.cfg`, which the rasterizer reads.
- The fork's name, OpenMW RTX, in the launcher's and the wizard's titles, their translations and the menu entry.
- The port to SDL3, for the pixel density and display scale a fractionally scaled Wayland desktop sets:
  - `[Video] gamma` is the renderers' own (`PingPongCanvas`, the tone pass), as SDL3 has no gamma ramp, and `[Video]
    contrast` goes with it;
  - a controller's buttons are bound by place (`SDL_GAMEPAD_BUTTON_SOUTH`);
  - a face button is named by the label its pad prints, in the settings and in `^` text as on its icon
    (`SDLUtil::gamepadButtonLabel`);
  - the mouse's relative motion is SDL's own, unscaled by the pixel density (`SDLUtil::packagePointerMotion`), so the
    camera turns as far on a scaled display as on another;
  - a change of window mode waits for the window to leave fullscreen, and a window holds a display mode in exclusive
    fullscreen alone, never one of a display it left (`SDLUtil::setVideoMode`);
  - a Lua cursor is sized in the frame's pixels (`Presentation::shownScale`);
  - where Wayland refuses relative mode and warps, the pointer goes unwrapped (`InputWrapper::mWarpMovesPointer`);
  - a hidden, minimized or occluded window draws nothing and pauses, read from the window's flags
    (`SDLUtil::isWindowShown`), as KWin suspends a minimized window and reports it occluded (KDE bug 492924);
  - `[Video] window width/height` hold the desktop's unit (`WindowListener::windowSized`), and only a restored window's
    size is stored (`SDLUtil::isRestoredSize`), where a size in pixels shrank at every start and a maximized size opened
    the next start's window that large.
- The fonts rasterized again while the game runs (`docs/architecture.md`, "A live scale and font size"):
  `Gui::FontLoader` keeps its TrueType fonts and refits them in place (`FontLoader::fit`); each font file's bytes are
  held (`MyGUIPlatform::DataManager::hold`); every text sub-widget and list is the fork's (`Gui::FontUsers`,
  `Gui::TrackedText`, `Gui::ListBox`) in MyGUI's factories; a book page drops its book on a refit and its owner typesets
  it again (`BookPage::adviseRetypeset`); `Gui::InterfaceFonts` owns fonts and registries and refits them at every
  layout (`WindowManager::fitFonts`). The cursor, the windows, the local map and the inventory follow the scale, the
  map's tiles drawn again once no loading screen is up (`WindowManager::redrawMaps`, from `updateVisible`), and
  `[GUI] scaling factor` applies live from a settling slider (`Gui::SettlingScrollBar`).
- `[GUI] font size` read from the fonts' owner alone (`FontFit::mFontSize`, `MWBase::WindowManager::getFontSize`, held
  by a source scan): `FontWrapper` goes, a book is typeset at a stated size (`BookTypesetter::create`), a window with
  rows sized by it lays them out again (`WindowBase::refitText`), and `omw/mwui` follows (`_onFontSizeChanged`). It
  applies live from a slider under the interface scale.
- The launcher's look (`docs/look.md`): `Platform::Application` takes a `Platform::Look`, and `Graphite` dresses the
  launcher and the wizard in the fork's palette, skipping upstream's Windows dark mode, which the editor keeps; the
  toolbar's pages, the fallback icon theme, the contains-data mark and the wizard's four icons drawn from Lucide in
  place of Oxygen's PNGs, which leave the tree; an invalid profile name in the look's error ink.
- The launcher's window 900 by 760 at first with no minimum of its own, so Qt holds it to what its pages need; the
  content selector's game file list a third of its row and the search field two.
- The launcher's DLSS download, into `getUserLocalDataPath` (`LinuxPath`, `WindowsPath`): NVIDIA's feature library is
  the player's to install, and that folder is writable on every system. Every end but the player's own cancel says
  why, a transfer Qt timed out among them.
- A Light bolt that strikes no actor lights the surface it struck for the effect's duration
  (`files/data-mw/scripts/omw/surfacelight/`), as the user asked: built-in scripts through upstream's projectile hit
  handler, no engine code.

**Faults fixed**:

- **A script's reference lookup walked every reference of every loaded cell store** (the user's yes, 2026-11-18,
  `docs/research/2026-11-17-longest-frames.md`): `World::searchPtr`, `WorldModel::getPtrByRefId` and `getAll` asked
  each of some 3,065 stores, and a loaded store answered only by visiting its refs, 288 ms and 1.9 s frames on the
  handheld. A loaded `CellStore` keeps its merged refs' id hashes sorted, rebuilt with the merged list. `hasId`
  answers from them, and `search`, `searchConst` and `getAll`'s walk ask it first. The same refs answer, in the same
  order. `hasId` for a loaded store returned the inverse of its search, unreached until now. Cost: a conflict with an
  upstream edit to `CellStore::updateMergedRefs`, `hasId`, `search` or `WorldModel::getAll`.

- **A reference whose number names a master its plugin does not list is left out at load** (the user's yes,
  2026-11-21): `adjustRefNum` (`components/esm3/loadcell.cpp`) took one for the plugin's own and kept the 8 bits in its
  index, so every text of its number threw (`FormId::toString`) and the object failed to enter the world, logged as
  `failed to render`. Its 24 bits may be one of the plugin's own, as `MFR_Grass.esp`'s 0x0107355E is, so no number
  holds it: both cell readers read past it, said. Cost: a conflict with an upstream edit to `adjustRefNum`,
  `Cell::getNextRef` or `getNextMVRF`.
- **An empty fallback value ended the game at its start** (upstream #9213, the user's yes, 2026-11-21):
  `Fallback::validate` refused a token whose comma is its last character, so `fallback=Movies_New_Game,`, as a
  Morrowind.ini with its movies blanked imports, closed the game with `the argument for option 'fallback' is
  invalid`. An empty value is kept, which every reader takes as unset: the movies are skipped. Cost: a conflict with
  an upstream edit to `Fallback::validate`.
- **A stick let go in a menu kept turning the camera once the menu closed** (upstream #8863, the user's yes,
  2026-11-21): a menu keeps the axis events it acts on, so the controls never heard the stick come back.
  `BindingsManager` keeps each axis's value as the controls last heard it, and as the game leaves a menu
  `InputManager::changeInputMode` has `ControllerManager::catchUpAxes` read the sticks and tell the controls each axis
  that stands elsewhere (`catchUpControllerAxes`). Cost: a conflict with an upstream edit to
  `BindingsManager::controllerAxisMoved` or `changeInputMode`.
- **Alchemy's filter forgot its selection after each potion** (upstream #8143, the user's yes, 2026-11-21): MyGUI's
  `ComboBox::removeAllItems` drops the selection and keeps the caption, so the wheel stepped from the first item.
  `AlchemyWindow::updateFilters` puts its items back through `Gui::replaceComboBoxItems`
  (`components/widgets/comboboxitems.hpp`), which keeps the selected item. Upstream fixed the same bug in place
  (b7286417b4, ccb2f3bc9f), and its merge kept the helper with upstream's addition: a selected entry the list no
  longer holds clears the filter, and the helper empties its caption. Cost: a conflict with an upstream edit to `updateFilters`.
- **The launcher dropped from the load order every file no data folder held** (upstream #7300, the user's yes,
  2026-11-21): `ContentModel::setContentList` skipped a name it found no file of, so the next save wrote the list
  without it, and a data folder off its drive saved none at all. Such a name now stands as a missing file, checked
  and shown with the error icon, as a missing file another config names already stood; a folder read later that
  holds it fills the entry. Cost: a conflict with an upstream edit to `setContentList`.
- **A murder no one saw was charged, and a killing blow was an assault besides** (upstream #8818, the user's yes,
  2026-11-21, the original game's way): `commitCrime` let any NPC in the alarm radius report a murder unseen, and
  `Npc::onHit` reported the blow before its damage, so a one-hit kill while sneaking unseen gave 1,000 and 40 gold,
  where Morrowind.exe gives none ([UESP](https://en.uesp.net/wiki/Morrowind:Crime): a sneak-attack kill in one
  hit draws no murder bounty, a witness to the death charges murder). A murder now needs a witness who sees it,
  as every crime does; the victim reacts to a blow once it has taken it, and an assault on a victim the blow
  killed is the murder's. The integration suite holds both (`test_lua_api`, `struck.lua`). Cost: a conflict with
  an upstream edit to `commitCrime` or `Npc::onHit`.
- **A digit typed on the keypad also moved the slider under the pointer** (upstream #8552, the user's yes,
  2026-11-21): a field takes a key that types text, and the test took a keypad key for none, as its keycode
  carries SDL's scancode mask; the key reached the look action it is bound to, which a menu turns into the wheel.
  `SDLUtil::typesText` answers it, the keypad's digits typing with NumLock on as SDL's `hide_numpad` maps them,
  and any character's key typing, where `isprint` took `é` and its like for none and the key acted in the game too.
  Cost: a conflict with an upstream edit to `KeyboardManager::keyPressed`.
- **A key's `symbol` in Lua was a stray byte past ASCII, and nothing past Latin-1** (the user's yes, 2026-12-24): a
  script's `key.symbol == 'ö'` was never true, and Czech's `č` came empty, where `input.lua` promises any symbol that
  can be represented. `SDLUtil::keySymbol` spells the character in UTF-8; an ASCII key's symbol is as it was. Cost: a
  conflict with an upstream edit to `symbol` in `inputbindings.cpp`.
- **The mouse's motion over a loading screen, a movie or a blocking message box came out as one frame's** (the
  user's yes, 2026-11-21, beside upstream #8483, which the fork's SDL3 does not show): SDL sums every motion until
  `SDL_GetRelativeMouseState` reads it, whatever events were flushed, and `MouseManager::update` read it only
  while controls were on, so `input.getMouseMoveX` and `Y` jumped once they came back. `InputManager::update` has
  `MouseManager::takeFrameMotion` read it on every update. Cost: a conflict with an upstream edit to
  `MouseManager::update` or `InputManager::update`.
- **Far from the world's origin a body walked on a float's grid, and at a speed rounded to it** (upstream #4175, the
  user's yes, 2026-12-06, `docs/research/2026-12-05-a-far-land-on-a-float-grid.md`): the movement solver, the stepper
  and the tracer computed an actor's place in floats, what the physics interpolated between two steps was narrowed on
  its way to the reference, and the scene node held a float, which steps by 0.0625 units past 524,288. A place is a
  double from `ActorFrameData::mPosition` and `ProjectileFrameData::mPosition` through `ActorTracer`,
  `Stepper::step`, `Actor::setPosition`, `PtrHolder::mSimulationPosition`, `World::moveObject` and
  `RenderingManager::moveObject` to `SceneUtil::PositionAttitudeTransform::_position`, and narrows once, into
  `ESM::Position`; `Misc::Convert::toBullet` takes a `Vec3d`, and `MWBase::World` includes the type its callers
  convert to. `interpolateMovements` adds the step scaled where it blended two places by two float weights, which
  fall short of one by up to 2^-25 of the place, and is declared in `mtphysics.hpp` for its test. Velocities, normals, offsets and extents stay floats. Cost: a
  conflict with an upstream edit to those lines, which its move from OSG's vectors to glm's makes once
  (upstream !5795); sixteen bytes a scene node, 312 for 296; a scene written by `SceneUtil::writeScene` holds a node's position as
  doubles.
- **An object a script moved by an offset moved at a pace rounded to a float's grid, and far from the world's origin
  might not move** (the user's yes, 2026-12-06, the same note): `World::moveObjectBy` added each frame's offset to the
  reference's record (`ESM::Position`), the format's floats kept as the live place, so `MoveWorld x 2` at x −966,934
  ran at 3.75 units a second at 60 frames a second and stood still at 144. `RefData` owns the place in doubles
  (`getWorldPosition`, `setWorldPosition`) and narrows its record's position from it in that one setter; `setPosition` takes a
  position a record states, and `setRotation` a turn alone, which `World::rotateObject` writes, so that a script
  turning and moving one object does not put its place back on the floats. `World::moveObject` writes the place,
  `moveObjectBy` takes its offset in doubles and adds it to the place, the physics' `Object` and `Actor`
  (`updatePosition`, `adjustPosition`, a holder's first place) read it, and `SetPos` takes its offset from it, which
  lands an actor on the place asked. Every other reader is handed the record as before, and a save writes it. Cost:
  a conflict with an upstream edit to those lines; 24 bytes a reference, 208 for 184.
- **A world position has a type of its own on its way from the physics to the scene node** (the user's yes,
  2026-12-06; `docs/architecture.md`, "A world position is `Misc::WorldPosition`"): `osg::Vec3d` becomes an
  `osg::Vec3f` wherever one is asked for, with no line saying so, which is how the two faults above compiled.
  `PtrHolder`'s shown place and its constructor, `interpolateMovements`, `PhysicsSystem::mActorsPositions`,
  `World::moveObject`, `RefData::getWorldPosition` and `setWorldPosition` (`getPlace` and `setPlace` before), and
  `RenderingManager::moveObject` take and return `Misc::WorldPosition` (`components/misc/worldposition.hpp`), which
  converts to no vector: it leaves by `fromOrigin` for the scene node and Bullet, and by `narrowed` for the record,
  a cell's lookup and a sound. Seventeen callers that hand `moveObject` a record's floats say so,
  `Misc::WorldPosition(pos.asVec3())`. The solver's own arithmetic, the scene node and the camera keep `osg`'s
  vectors. Cost: a conflict with an upstream edit to those lines and to the seventeen calls, and an upstream call of
  `moveObject` that arrives in a merge takes the wrapping before it compiles.
- **Standing a reference on the ground put its x and y back on its record's floats, and a strike on the water came
  through the seam as floats** (the user's yes, 2026-12-06): `World::adjustPosition` changes a height alone, and read
  and wrote all three axes of `ESM::Position`; it keeps the world position and replaces its height, which
  `PhysicsSystem::traceDown` and `MovementSolver::traceDown` take and return as `Misc::WorldPosition`, computed in
  doubles from `Actor::getCollisionObjectPosition`, an `osg::Vec3d` now. `World::fixPosition` and
  `Scene::changePlayerCell`, the trace's other callers, hand it a position.
  `RenderingManager::emitWaterRipple` takes a `Misc::WorldPosition`, as the game's own wakes do
  (`WaterWakes::strike`), so Bullet's hit point reaches the ripples whole where `ProjectileManager` handed it to a
  float vector. Cost: a conflict with an upstream edit to those lines.
- **The log's listener was replaced with no lock while other threads logged through it** (the user's yes,
  2026-12-06; `docs/architecture.md`, "The log's listener is assigned under the log's own lock"):
  `Debug::setLogListener` assigned a global `std::function` that a logging thread reads and calls under `Log`'s
  mutex, which the setter did not take, and the harness's tour replaces the listener with the cell reader, the
  texel hands, the navigator and the physics running. `Debug::lockLog` (`components/debug/debuglog.hpp`) lends the
  mutex, and the setter assigns under it. Cost: a conflict with an upstream edit to those lines.
- **An actor that walked between two loaded cells stopped ringing the water once the cell it left unloaded** (the
  user's yes, 2026-12-06; `docs/architecture.md`, "Who rings the water is decided above the seam and carried by
  the frame"):
  `RenderingManager::updatePtr` told neither renderer's list of emitters, upstream's `Water::updateEmitterPtr`
  having no caller, so the handle kept named the cell left and went with it. Who rings the water is the game's
  own list now (`MWRender::WaterWakes`, in `FrameDescriber`), decided once a frame into `SceneFrame::mRings`:
  `RenderingManager`'s `addWaterRippleEmitter`, `removeWaterRippleEmitter`, `emitWaterRipple`, `removePlayer`,
  `removeObject`, `setupPlayer` and `removeCell` tell it where they told the renderer, `updatePtr` tells it of the
  change of cells, and `notifyWorldSpaceChanged` and `describeFrame` drop the strikes not yet pressed.
  `ripplesimulation.cpp` and `water.cpp` are as they were: the rasterizer presses the frame's rings through
  `Water::emitRipple`. Cost: a conflict with an upstream edit to those lines of `renderingmanager.cpp`.
- `Files::LinuxPath` took a failed `read_symlink` for the executable's path (`ec.value() != -1` holds for every error).
- `SettingsFileParser::saveSettingsFile` and `StateManager::saveGame` wrote in place, so a crash or a full disk left
  part of either: both write through `Platform::writeWhole`, synced (`openmw-platform-io`), and a save the system could
  not confirm on the disk is a warning.
- The SDL3 port truncated a window's size over its pixel density (`SDLUtil::windowPoints` rounds).
- `SDLUtil::InputWrapper` logged an event type in hex without `std::dec`, which left every later number in hex.
- `CSVRender::SceneWidget`'s background gradient gave its colours an alpha of 1 of 255, the `1.0f` of the floats they
  were before they became bytes: opaque now.
- `openmw_settings_window.layout` gave `ScriptBox` its `name` twice, which an XML parser refuses.
- OSG's COLLADA reader was handed a stream it parses as a C string, past the model into the heap: a nought now ends the
  bytes (`aColladaModelLoadsWhateverWasReadBeforeIt`). And a COLLADA rig's state set was deep-copied down to its images,
  which read past a block-compressed image's buffer on Windows; the rig is copied with its state set shared.
- `GetMasserPhase` and `GetSecundaPhase` read a new moon until the sky dome existed; they read the date's phase, and the
  last exterior's after that (`WeatherManager::getMoonPhase`).
- The void reset in `Scene::playerMoved` measured against a point every interior lowered and no moved object changed:
  `MWWorld::LowestPoints` holds the active interior's, kept by `World::collisionObjectChanged`, and
  `PhysicsSystem::updateScale` scales at once (`void reset in an interior reads that interior alone`).
- The cell preloader missed what inserting an actor builds: `Npc::getModelsToPreload` lists an unmet NPC's worn parts
  (`MWClass::appendRecordWornParts`), and `CreatureLevList::getModelsToPreload` every creature the list may spawn: up to
  57 of a crossing's 293 ms slow frames on a large content list.
- The navmesh job queue ranks a due delayed job with the rest (`JobQueue::pop`), where a near tile changed twice waited
  behind every farther one; the updater takes its clock (`DetourNavigator::Clock`), so a delay test no longer races the
  wall.
- The launcher wrote its shown language's encoding over `openmw.cfg`'s at every Play, turning `win1251` into `win1252`:
  it shows a language that reads the game's encoding (`Config::languageForEncoding`), from one table
  (`Config::encodingOfLanguage`).
- `Scene::addPostponedPhysicsObjects` gave a script's placed object physics and no navmesh place; it now takes
  `addObject`, as every collision object does (`test_script_placed`).
- `SceneUtil::registerSerializers` is called by `SceneManager` as it is made, without `skipGeometry`: the game read
  `SceneUtil::Material` models without the wrapper the editor alone registered, and the flag swapped `osg::Geometry`'s
  wrapper for an empty one. The editor's own call in `RenderWidget` goes.
- `RenderingManager::getFieldOfView` returned the override flag, 1°, wherever a field of view was overridden; the local
  map's view is built in double, as the ray tracer reads it.
- A post-processing integer is held to `int`'s range before conversion (`fx::Lexer::scanNumber`): Clang folded the check
  after it away.
- `Misc::StringUtils::toNumeric` refuses `inf` and `nan`, and reads floats by `from_chars` alone (a `static_assert`
  holds every toolchain to it): upstream's stream for Clang read `1.5x` and `0x10` otherwise.
- Base64 encodes a string shorter than a block (`extern/Base64`, `i + 2 < in_len`, approved 2026-11-14); MurmurHash3
  reads its blocks through bytes (`extern/smhasher`), not a misaligned `const uint64_t*`.
- `CSMWorldUniversalIdTest.shouldFailToConstructFromNoneWithInvalidType` builds its unknown type inside the enum's
  range, where `INT_MAX` was no value of it.
- `components/stereo/multiview.cpp`'s `sMultiview`, written and never read, goes: Clang 23's `-Wunused-but-set-global`
  stopped the build. The call in `configureExtensions` that logs multiview stays.

**One standard for the tree**, upstream's code held as the fork's:

- One set of warnings on every compiler (`cmake/Checks.cmake`), with the hunks that keep upstream's code clean, the
  `extern/sol3` patches included. `-Wsuggest-override` and
  `-Wzero-as-null-pointer-constant` hold everywhere, so eleven sources and six headers in OSG's style carry edits
  (2026-11-14). GCC's own asks (`-Wdouble-promotion`'s casts, the 34 `Crash::notNull`) left with GCC on 2026-11-12, but
  for an ESM4 group label's cast, which `-Wcast-qual` asks.
- `-Wconversion` and `-Wimplicit-fallthrough` on Clang, MSVC's `4244` and `4267` back on (2026-11-16): each implicit
  conversion is a `static_cast` to its destination, spelled `decltype` of the member where a template's record types
  differ, and a mixed comparison template (`ConstInfoSelectWrapper`'s ranges, the dialogue's `selectCompareImp`)
  compares in `std::common_type_t`; a braced list a range-`for` converts is a `std::array` of the element's type.
  `ESM::Class::CLDTstruct::getSkill` takes a `std::size_t` index, as `ESM::Faction`'s does; `Platform::File::tell`
  tests `lseek`'s `-1` before the conversion, where the comparison after it never held. The five cases that fell into
  `default: break;` end in a `break`. `extern/Base64` comes in as `SYSTEM`, as every other vendored project does.
- clang-format 23.1.5 with upstream's `.clang-format`, C++ LF on every clone: 294 sources reformatted, and a table in
  rows loses its trailing comma. `omw merge-file`, the merge driver, takes the layout out of each merge.
- Every CMake file laid out by gersemi 0.29.2 (`.gersemirc`), and upstream's tab check goes. Cost: a conflict with every
  upstream change to a CMake file, which the rewrite already costs.
- `.clang-tidy` (`omw tidy`) over upstream's code as over the fork's, each check whole or refused with its reason in the
  file, its fixes a commit each; upstream's `.clang-tidy` is replaced, its naming kept at the kinds upstream enforces.
  Fixes beyond the mechanical: members a constructor left unset given values, and enums given a zero (`ESM::AI_None`,
  `ESM::ActiveSpells::Flag_None`); `#if 0` deleted and `#if 1` unwrapped (`mwshadowtechnique.cpp`, `optimizer.cpp`, the
  ESM4 loaders); `pthread_sigmask` for `sigprocmask` in the crash image's handlers; `Files::LinuxPath` through
  `Platform::userHome` for `getpwuid`; `Crash::runMonitorIfAsked` returning the monitor's exit code for `std::exit`;
  `Misc::ScalableIcon`'s copy registered as the original is, which `updateAllIcons` missed. On Windows: flag enums
  holding `0x80000000` typed `std::uint32_t`; `LinuxPath` and `WindowsPath` compiled on their own system;
  `openmw-iniimporter` through `Platform::Process::commandLine` for its own `wmain`; `CS::Editor`'s pid file removed
  through an error code; `windowspath.cpp`'s registry read held to the string's size. Cost: a conflict with an upstream
  edit to the lines the fixes touched, and upstream code a merge brings that the checks refuse, which `omw tidy` names.
- Every header of `apps/` and `components/` guarded by `#pragma once`, upstream's 1,400 guards among them, written
  by `omw format`, which a merge runs, and held by `omw lint pragmas`; the headers GLSL reads keep their guards
  (`portable.h`). Cost: also a header upstream adds with a guard of another shape, which the lint names.
- Every conditional the pinned set and the compiler floors decide, unwrapped or deleted (2026-11-17): FFmpeg 4's paths
  and `osg-ffmpeg-videoplayer`'s two version headers; Bullet before 3.25's heightfield copy and debug lines; Qt before
  6.7; MSVC before 19.44's `operator==` overloads; GCC's test workarounds; 32-bit Windows; `NO_LUAJIT`, `USE_OPENXR`'s
  layout, `DEBUG_GROUPSTACK`, `O_BINARY`, and the physics profiler tab `BT_NO_PROFILE` never let a build show; OpenAL's
  `ALC_ALL_DEVICES_SPECIFIER` fallback; the test path fallbacks to `"."`; Qt 4's `Q_MOC_RUN` guards; the rasterizer's
  multiview, GLES and OSG 3.6.5 branches, the pinned OSG carrying OSG #1028's fix. `OPENMW_USE_UNSHIELD` is `0` or `1`
  on every build, read into `Wizard::sInstallsFromDisc`, and the installation page made by
  `Wizard::makeInstallationPage`, which a Windows build names only in a discarded branch. Cost: a conflict with an
  upstream edit to a branch it unwrapped.
- Macros a function or a template does (2026-11-17): the vendored OpenAL Soft 1.23 headers go for the set's
  `<AL/alext.h>`, `<AL/efx.h>` and `<AL/efx-presets.h>`, whose event callback type is `noexcept`; the GL enum fallbacks
  for Khronos's `<GL/glext.h>` after OSG's headers, which ends `GL_RGB10_A2` spelled as `GL_RGB10_A2UI`'s value and the
  name `GL_SRGB_ALPHA8`, which is GL's `GL_SRGB_ALPHA`; `CONTROL` as a template on the member pointer;
  `MATERIAL_FUNC` as function templates on the accessors, held by a round-trip test; `COMPARE_BINDING` as an ordered
  comparison of the bindings, held by the optimizer's test; MyGUI's platform macros as functions that take the call
  site as a `std::source_location`; `RUN_TEST_FOR_TYPES` as `forEachType`; `EXPECT_ERROR` as `Testing::expectError`;
  the editor's hand guard around `Q_DECLARE_METATYPE(std::filesystem::path)` as one header. `cppcoreguidelines-macro-
  usage` on. Cost: a conflict with an upstream edit to a macro's uses.
- Includes in AGENTS.md's five blocks, which clang-format forms (`IncludeBlocks: Regroup`, 2026-11-17), and every
  quoted path of another folder spelled from the root (`"../mwbase/world.hpp"` is `<apps/openmw/mwbase/world.hpp>`),
  which `omw format` writes and `omw merge-file` writes on upstream's side too: 1,528 sources. Cost: a merge's
  conflicts stay where the edits overlap, as the merge driver lays out both sides first.
- Every integer type as `<cstdint>`'s fixed widths, `std::`-qualified (AGENTS.md, "Fixed-width integers", 2026-11-17):
  2,019 sources rewritten by `omw format`, which `omw merge-file` applies to upstream's side, and held by
  `google-runtime-int` and `modernize-deprecated-headers`. Each `long` chosen by hand: the Lua `seek` offset is
  `std::int64_t`, which ends its 32 bits on Windows; a code point `std::uint32_t`; an API's own `long` kept with its
  reason. The editor's queued scroll calls its slot through a lambda, not a string, and the launcher's skip-menu box its
  slot by member, not by name, which Qt matched as the text `stateChanged(int)` and never connected. A declaration a
  cast initialises is `auto` (`modernize-use-auto`, which a type name of five letters or more now reaches). Cost: a
  conflict with an upstream edit only where it overlaps the fork's, as the merge driver rewrites upstream's side first.
- No system branch outside `components/platform` (2026-11-17): the calendar through `Platform::localTime` and the new
  `universalTime`; the idle thread priority through `Platform::lowerThisThreadToIdle`, its error the system's (Linux's
  from `pthread_setschedparam`'s result, where `errno` was read); the console, its colours, the executable's suffix,
  binary standard error and whether names ignore case through `Platform::Process` and `Platform::File`;
  `Files::LinuxPath` and `Files::WindowsPath` one `Files::TargetPath` over `targetpathlinux.cpp` and
  `targetpathwin32.cpp`, with the application's folder name there; `Platform::Application`'s dark mode in
  `applicationwin32.cpp`; `Platform::init` a pair; `WinMain` and AMD's export in `mainwin32.cpp`, both entries
  running `OMW::runGame`, where `WinMain` called `main`; `std::endian` for the byte order; the editor's dark
  resource and its numeric locale on every system. The MSVC debug runtime's log sink goes, as no build links that
  runtime; the launcher's undefined `expansions` goes. Cost: a conflict with an upstream edit to a branch it moved.

**The build** (`docs/build.md`). Cost: a conflict with every upstream change to a CMake list, an option, a found package
or the install, which the merge places in this layout:

- `CMakePresets.json` and CMake 4.4 at least, every check for an older one gone; the raised Boost minimum; no module
  scan; the ccache fallback; MSVC's embedded debug information; `$<COMPILE_LANGUAGE:C,CXX>`, which keeps the C++ flags
  off Crashpad's MASM.
- Every library from the static vcpkg set (`vcpkg.json`), in place of the system's on Linux and upstream's prebuilt set
  on Windows (`CI/deps_versions.msvc.sh` goes): packages found by their own CMake files or pkg-config, no version
  floors, fetched projects from their pinned archives alone. The finders the set replaces go (`FindFFmpeg`, `FindLZ4`,
  `FindMyGUI`, `FindOSGPlugins`, `FindLIBUNSHIELD`, `FindLuaJit` with `LibFindMacros` and `COPYING-CMAKE-SCRIPTS`,
  `FindGMock`, `FindSphinx`), with `CheckBulletPrecision` and `CheckLuaCustomAllocator`. OSG's plugins link static,
  registered in one generated file (`osgplugins.cpp.in`), so `Misc::checkRequiredOSGPluginsArePresent` goes. libunshield
  found by header and archive, Boost in one `find_package`, Google Test and Benchmark under one `BUILD_TESTING`.
- AlmaLinux 8 with gcc-toolset-15 for CI's Linux builds, the set and the release image
  (`env/install_almalinux_deps.sh`), so the AppImage runs on glibc 2.28; Ubuntu 26.04 for a desk and the tsan job
  (`env/install_ubuntu_deps.sh`, with `install_debian_deps.sh` folded in). Both build with the pinned Clang over GCC
  15's libstdc++.
- The top-level `CMakeLists.txt` split by responsibility (`cmake/Options.cmake`, `Dependencies.cmake`, `Install.cmake`,
  `Flags.cmake`, `extern/`, `files/`, `files/lang/`), the version from `project(VERSION)`; CPack, NSIS, `vcredist` and
  the branches below the compiler floor go.
- `openmw-components` and `openmw-components-qt`, every app, test and benchmark naming its files in `target_sources`
  lists with headers as file sets, in place of the stem macros (`add_component_dir`, `add_openmw_dir`, `opencs_units`,
  `openmw_add_test`), `file(GLOB)` and the hand-made unity build (`enable_unity_build`, `OPENMW_UNITY_BUILD`); keyword
  links; Qt's resources through `AUTORCC`; `openmw-navmeshtool` without its library; the platform folder's own list for
  Windows and Linux alone. `add_subdirectory(rtx)` adds the fork's benchmarks beside upstream's.
- `components-tests` links SDL ahead of Qt (`apps/components_tests/CMakeLists.txt`): each static library defines
  Wayland's colour management tables, and with Qt's version 1 linked SDL's Wayland driver crashed at its start under a
  compositor that sends version 2's event.
- Every setting on a target: imported targets carrying headers and definitions, sol3 a target, Windows's trims and
  MSVC's options one interface target, in place of directory-wide includes, definitions and options.
- Every option and cache entry named `OPENMW_*` (`BUILD_OPENMW` is `OPENMW_BUILD_GAME`): GitLab's pipeline, the names'
  only outside reader, is gone.
- One build in place of upstream's switches: each configuration's flags in `cmake/Flags.cmake`
  (`CMAKE_USER_MAKE_RULES_OVERRIDE`) with the sanitizers, MSVC's runtime and position-independent programs; only
  `RelWithDebInfo` and `Release`; line tables and frame pointers in Release; warnings as errors by
  `CMAKE_COMPILE_WARNING_AS_ERROR` for `OPENMW_CXX_FLAGS` and `OPENMW_MSVC_WERROR`; LTO by
  `CMAKE_INTERPROCEDURAL_OPTIMIZATION` for `OPENMW_LTO`. Gone: every `OPENMW_BUILD_*`, plain Lua (`OPENMW_LUAJIT`; the
  sources' `NO_LUAJIT` branches stay), the system's TinyXML (`OPENMW_SYSTEM_TINYXML`), coverage, precompiled headers
  (`OPENMW_MSVC_PRECOMPILED_HEADERS`), `OPENMW_MP_BUILD`, the console option, `/cgthreads1` (the fork's Windows runners
  have 16 GB), and the system-install layout (`OPENMW_LOCAL_INSTALL`, `GLOBAL_*`, the global `files/openmw.cfg`): one
  portable layout everywhere, and single-config generators (`get_generator_is_multi_config` goes). One Windows manifest
  for every program (`files/windows/openmw.manifest`).
- Dead or constant CMake gone: `escape_regex_control_characters.cmake`; the configure-time commit date; the
  `OPENMW_RESOURCES_ROOT` guards; the install components; `extern/`'s empty `CMAKE_CXX_CLANG_TIDY`; GCC's
  `-Wno-maybe-uninitialized`; `CheckOsgMultiview.cmake` (the pinned OSG has none); `files/data-mw`'s non-Ninja configure
  dependency; `OPENMW_USE_UNSHIELD`; `copy_resource_file` and its kin for `configure_file`; one runtime folder name;
  `cmake/OpenMWMacros.cmake` and `CMAKE_MODULE_PATH`, its last helpers (`pack_resource_file`, `openmw_qt_platforms`)
  written out at their one caller.
- The version filled once: a build needs a Git clone, so `GIT_CHECKOUT` and the empty-hash fallback go; the templates
  read `PROJECT_VERSION*`, and `cmake/GitVersion.cmake` fills the commit and the tag at every build.
- A build names itself `OpenMW-RTX <release>` over `based on OpenMW <version> (<upstream commit>)`
  (`Version::getOpenmwVersionDescription`, read by the launcher's label too): the release from the nearest `rtx-v*` tag
  as the package names it, the commit the upstream side of the newest merge of upstream, both read from Git at every
  build. Upstream's own name and the commit's hash said who built nothing a player of the fork could tell apart. The
  help links (`Version::getDocumentationUrl`) name upstream's `latest` documentation in every build: they named its
  `openmw-<version>` wherever the commit was the newest tag's, which in the fork is its own release, and upstream had
  published no documentation of that version.
- `extern/`'s vendored projects (`osgQt`, `oics`, `osg-ffmpeg-videoplayer`, `smhasher`, `rgbcx`) as the tree's own
  targets, their warnings off from the directory's flags.
- The test binaries' `-Og` an interface target; the system's test support one object library; CTest runs each
  benchmark's dry run in place of CI's step.
- `omw translations [--purge]` in place of the `translations` and `purge-obsolete-translations` targets; `.qm` files by
  `qt_add_lrelease` for the deprecated `qt_add_translation`; Qt's own translations from `QT6_INSTALL_TRANSLATIONS`,
  `qtbase_` alone.
- The install: programs named once in `cmake/Install.cmake`; each program's own PDB (`$<TARGET_PDB_FILE>`); the game's
  and the CS's console by `WIN32_EXECUTABLE` on `$<CONFIG:Release>`; `install_fork_licenses` and `files/licenses/`;
  `InstallRequiredSystemLibraries`, as the fork ships a portable folder and no installer. An archive carries the
  programs, the licences, the configuration, the settings' defaults, the controller mappings and the run-time resources,
  without `README.md`, `AUTHORS.md`, the changelog, the rasterizer's `resources/shaders`, the post-processing shaders,
  the water's normal map, `resources/lua_api`, `defaultfilters`, the PDBs (published apart) and the AppStream metadata
  (`files/openmw.appdata.xml`, kept deleted), which an AppImage does not need.
- `openmw-lib` an object library: under MSVC's LTCG its archive reached 3.6 of the 4 GB `lib.exe` writes (LNK1248).

**Out of the tree**:

- GitLab's pipeline, macOS and Android: `.gitlab-ci.yml`, `.gitlab/`, the `CI/` scripts only it ran,
  `docker/generic-linux`, macOS's bundle (`files/mac`, `SignMacApplications.cmake`, `Files::MacOsPath`, every `APPLE`,
  `__APPLE__` and `Q_OS_MAC` branch), Android's entry (`androidmain.cpp`), `Files::AndroidPath`, its ICU cross-build,
  gl4es's manual start (`OPENMW_GL4ES_MANUAL_INIT`) and every `ANDROID` branch; with them the from-source and static
  builds of OSG, MyGUI, Bullet and ICU (`OSG_STATIC`, `MYGUI_STATIC`, `BULLET_STATIC`, `QT_STATIC`,
  `WholeArchive.cmake`) and the FreeBSD, OpenBSD and MinGW branches. `omw integration` pins the example suite's revision
  (`EXAMPLE_SUITE_REVISION`), which `upstream.yml` copies from upstream's pipeline. Cost: also a conflict with every
  upstream change inside a macOS or Android branch of a kept file.
- `docker/`, upstream's Ubuntu build, which cannot build through `omw`; the release container is
  `env/release-base.Dockerfile`.
- Upstream's project files with no use here: `.resubmitted_merge_requests.txt`, `.readthedocs.yaml`, `CONTRIBUTING.md`
  and `CODESTYLE.md` (the fork's rules are `AGENTS.md`), the Teal declarations and size scripts GitLab ran, `osg_stats.py` and
  `HOWTO-benchmark.md`; upstream's `docs/` (the user manual, its Docker build, the Doxygen reference and the `doc.hpp`
  files, `openmw-stage1.md`) and `manual/`. `docs/` holds the fork's own, the manual's `[RTX]` part in
  `docs/settings.md`; `.editorconfig` covers the fork's shaders and loses stages with no file.

**The fork's own files**: `README.md`; `env/`, upstream's `CI/` renamed for what it holds; the workflows; the root
tooling (`CMakePresets.json`, `.clangd`, `.zed/`, `omw`, `omw.cmd`, `.claude/skills/`, `.gitattributes`, `.gitignore`);
and `AUTHORS.md` rewritten as Markdown, every list sorted, the fork's section first, no name dropped. Cost: a conflict
with every upstream edit to `AUTHORS.md`, which the merge resolves by adding the name to its list.
