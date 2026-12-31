# Upstream changes

The fork's changes to upstream code that stay, each approved by the user, with its reason. A change to upstream code
that is not here is held to `AGENTS.md`'s first rule: proposed, made only on the user's explicit yes, then added here.

A change's cost is a conflict with an upstream edit to the lines it names; an item states only a cost past that.
`upstream.yml` keeps deleted every path `.github/kept-deleted.txt` lists, so an upstream edit to one holds no merge. A
file deleted here that the list leaves out is a conflict when upstream edits it, so that the edit is carried over by
hand.

**The seam**, `MWRender::Renderer`, which both renderers stand behind, so the game owns no OpenSceneGraph viewer. A
conflict here resolves by keeping the seam:

- `OMW::Engine` loses `createWindow`, its viewer, `Stereo::Manager`, `Resource::Profiler`, the `StatsHandler` and
  `OPENMW_OSG_STATS_FILE`: the renderer owns the window and its frame. Upstream's `StartupScreen` goes with the viewer,
  and its files with it (`files/logo/`, `files/shaders/compatibility/logo.vert` and
  `files/shaders/compatibility/logo.frag`, kept deleted).
- `OMW::Engine` always has a host, which makes the renderer (`EngineHost::createRenderer`), and `runApplication` hands
  it the played game's, `MWRender::PlayedHost`: the engine names no renderer, so the ray tracer's game side is a library
  over the game's (`openmw-rtx-game`, `apps/openmw/mwrender/rtx/CMakeLists.txt`), and `openmw-lib` links the settings'
  ray tracing names alone (`apps/openmw/CMakeLists.txt`). Cost: about ten lines of `engine.cpp`, three of `main.cpp`
  and four of the CMake list.
- `MWWorld::World::init`, `RenderingManager` and `MWGui::WindowManager` take the `Renderer`; `SDLUtil::InputWrapper`
  takes a `SDLUtil::GraphicsListener` (`MWInput::RendererKeys`), so a key whose request the renderer declines (F3, F4)
  is told to the player.
- `CharacterPreview`, `LocalMap` and `GlobalMap` stand on the renderer's `OffscreenView` and `MapOverlay`; the
  post-processor's exterior flag comes from `GlWorld`.
- `Renderer::support` is asked where the console, Lua and F2 would toggle what does nothing under the renderer, and
  Lua's shader reloads ask the renderer (`debugbindings.cpp`). A script's post-processing shader under a renderer that
  declines the chain loads by name and draws nothing, where it stopped at the null post-processor
  (`postprocessingbindings.cpp`).
- MyGUI's backend behind `MyGUIPlatform::GuiRenderManager` (`components/myguiplatform`), and `VideoWidget`'s texture
  through `MyGUIPlatform::shareTexture`.

**The rasterizer's picture**, each moved where the ray tracer needed it and upstream's was wrong:

- the optimizer merges in child order, not address order;
- an exterior map tile keeps its land where the quad tree did not build the chunk yet;
- both renderers draw at `[Video] resolution x/y`, shown scaled into the window (`Misc::Presentation`). An upstream
  settings file's window size moves to the window on the first start, a migration `Settings::Manager::load` runs on
  every config dir's `settings.cfg` and not on the last alone, as the harness reads the player's file under its run's
  own.

**One rule both renderers read**, moved out of the rasterizer's code into a header or a helper:

- the cloud shell's and the star dome's fade (`components/sky/vertexrules.hpp`); the sky's clocks in `components/sky`,
  with `SkyManager` split from `Precipitation`; the moon's phase continuous in game time
  (`MWWorld::MoonModel::phaseEighths`);
- the ripple's and the sea's rules (`ripplerules.hpp`, `searules.hpp`), which `RippleSimulation` reads;
- the grass's density (`DensityCalculator` in `groundcoverdensity.hpp`, out of `groundcover.cpp`);
- the auto normal and specular maps: upstream's loaders attach them (the NIF loader, the COLLADA post-load visitor and
  the terrain storage, by the game's rules for the file), and `SceneManager::setAutoMaps` stands in place of the five
  pattern setters, handing `NifOsg::Loader` the rules so the ray tracer's switches reach the loaders, and
  `getAutoMaps` reads them back from there, the one place they are kept. What remains in
  `components/shader/automaps` is the fork's: the tangents `MapVisitor` builds where no shader visitor runs, the unit
  rule both renderers read (`coordinatesFor`), and the companion files the preparation keys on
  (`appendCompanionPaths`, which follows the loaders' rules, Oblivion's among them);
- the reference walk `ObjectPaging` hands the ray tracer (`visitESM3References`, `visitESM4References`,
  `Terrain::RefKinds`, `Terrain::PagedCellRef`), filtered by what each renderer takes;
- the terrain storage's making (`makeTerrainStorage` in `terrainsettings.hpp`), so the content's preparation asks for
  the same ground maps as the game.

**What the ray tracer reads of the game**, each an accessor, a stamp or a hook on state upstream already keeps:

- `Terrain::World::getActiveGrid`; `LightController`'s type and colour; `LightSource`'s controller, source radius and
  const light; `RigGeometry`'s skeleton, influences, bones, skin matrix and `hasSkeleton`; `Skeleton::markReached`;
  `PaintedTexture`, `ImageRegion` and `OffscreenFraming`; `Animation`'s glow fade and the glow light's radius;
  `World::getStormDirection`; the projection offset beside the projection; `Precipitation::isShown` and its occlusion
  setting; and the terrain's height solved in double, so both grounds agree on every OSG build.
- Stamps: `SceneUtil::StableIdentity` on every cell and reference root, so the mirror tells roots apart without
  addresses; `SceneUtil::LampBody` on a light's group, so a lamp's model adds no glow its light already delivers;
  `SceneUtil::EmbeddedImage` on an image a NIF carries inside it, which has no file to key by.
- `SceneUtil::StateSetUpdater::getGeneration`, which `reset` bumps, so the mirror's copy of a glow follows a reset.
- `SceneUtil::GlowUpdater::getTextures` and `getTexUnit`, and `NifOsg::FlipController::getTexSlot`: the mirror holds
  every frame of a flipbook ahead of its turn (`docs/scene.md`, "A flipbook's every frame stands with its
  material").
- The pose hook in `RenderingManager`'s intersection visitor (`Renderer::poseForIntersection`): the ray tracer culls no
  world, so the crosshair met every actor in its bind pose.
- `LocalMap::requestMap` asks again for a tile the renderer gave up (`OffscreenView::isAbandoned`).
- The visibility gates (`MWScript::VisibilityGates` and what feeds them): without them distance stands scripted stages
  the game keeps down.
- `~Engine` joins the Lua worker first and drops the world before the script manager, which the cell reader marks gates
  through.
- What the histories must hear: a reference moved with its physics placed outright is a jump (`World::moveObject`,
  `notifyJumped`), and a clock moved a quarter of an hour past the frame's step (`MWWorld::HourWatch`), a rest, a wait
  and a teleport are cuts.
- `OMW::Engine::go`'s loop paced by `Renderer::openFrame`, where the viewer and the engine's own limiter paced it.
- `MWWorld::WeatherManager` settles a `MWRender::SkyState` that both renderers read, where it set each value on the
  rasterizer's sky.
- `MWGui::LoadingScreen` draws through `Renderer::renderLoadingFrame`, without the viewer's traversals.
- `SceneUtil::LightSource`'s copy constructor copies the source radius and takes the copy's own controller out of its
  cloned callback chain.
- `components/platform/platform.hpp` says of `init` that it tunes the heap too, on both systems.
- `components/platform/filestdio.cpp`, for a system the fork does not build for, is deleted. A conflict where upstream
  edits it resolves by leaving it deleted.
- The loading screen's preparation (`Rtx::ContentPreparation` in `Renderer::prepareContent`), which a large mod list
  waits minutes in: `ESMTerrain::Storage::getLayerInfo` public, `Store<ESM::LandTexture>`'s `begin` and `end`, the
  `PreparingContent` label in six languages and a note above it (`Loading::Listener::setNote`).
- `Resource::SceneManager::setModelPrograms`, so a renderer that compiles no GLSL loads models without programs;
  `SceneManager::letGo` and `GenericResourceManager::removeFromCache`, so the preparation lets go of a model with the
  last job reading it.
- `components/settings` naming the core's `Upscale` and `MAX_BOUNCE_RAYS`, which `[RTX]` stores and sanitizes, as the
  launcher and the settings window do to show them: from `components/rtx/options` and `components/rtx/shaders`, two
  libraries that `openmw-components` links and that link nothing of it, so the settings and the ray tracer are no cycle
  of libraries (`components/CMakeLists.txt`).
- The world's wholeness, asked where the cells change (`Renderer::standWhole`, empty for the rasterizer):
  `Scene::update` after a grid change a walk requested, `Scene::changeToExteriorCell` after its `changePlayerCell`, and
  `Scene::changeToInteriorCell` before it fades in. The ray tracer stands its world apart from the graph, and nothing
  pops in only where it waits there. Asked before `changePlayerCell`, it described the cell left.

**How content is loaded** (`docs/content.md` and `docs/memory.md`), kept in the fork rather than offered upstream; a
merge that touches `components/resource`, `bsa`, `files` or `platform/file*` resolves against it:

- The caches of what is read from files are a class of the fork's own (`Resource::BudgetedObjectCache`), beside
  upstream's `GenericObjectCache`; `GenericResourceManager` and `ResourceManager` take the cache's type.
- The caches kept by a byte budget in one least-recently-used order (`Resource::CacheBudget`) in place of `cache expiry
  delay`, each load stating its bytes (`Resource::Loaded`). `ResourceSystem` owns the budget and the
  `Resource::MemoryArbiter` that derives it on a thread of its own, which also destroys what was evicted;
  `BudgetedObjectCache::update` stamps in runs, the lock let go between them. Cost: also a conflict with the managers'
  constructors, `ResourceSystem`'s, or the physics system's shape manager.
- One load a key in flight (`BudgetedObjectCache::getOrLoad`), which `SceneManager::getTemplate`, `NifFileManager::get`,
  `ImageManager::getImage`, `KeyframeManager::get` and `BulletShapeManager::getShape` load through: two threads that
  missed one model both loaded it.
- `ConstrainedFileStreamBuf::xsgetn` reads a request no smaller than its buffer straight into the caller's memory.
- An archive opened once and read by position (`Platform::File::readAt`), where each entry opened it again:
  `Bsa::BSAFile` holds a `Files::SharedFile`, and each entry's `ConstrainedFileStreamBuf` its own position. `read`,
  `seek`, `tell` and `SeekType`, which nothing calls since, are gone; `size` is one `fstat`, and `open` passes
  `O_CLOEXEC`. Cost: an upstream caller of the three needs them back.
- `Platform::File::open` and `size` throw `std::system_error` on Windows as on POSIX, where they threw
  `std::runtime_error` with the number in its text.
- No model is read whole for a hash before it is parsed: `Nif::Reader::parse` and `Resource::load` leave it out, as its
  one reader was the navmesh database the fork replaced. What carried it (`NIFFile::mHash`, `BulletShape::mFileHash`,
  `fileHash`, `Files::getHash`) stands as upstream declares it, empty, since every merge would bring it back.
- `CellPreloader::preload` skips a cell while the caches stand past their budget with everything in use, and
  `Scene::preloadTeleportDoorDestinations` asks the same (`CellPreloader::admitsPreload`) before it loads a door's
  destination: a preload is a guess.
- `CellPreloader` takes the renderer, and its work item tells it each model it loaded (`Renderer::notePreloaded`), so a
  crossing's textures are known ahead (`docs/scene.md`, "What the game preloads is asked ahead").
- `CellPreloader::isTerrainLoaded` reads the resource system's expiry delay, where it read the scene manager's: a
  budgeted manager has none, so every exterior crossing preloaded the terrain again.
- A model's texture holds the file's header and not its texels where the renderer reads texels itself
  (`ImageManager::getModelImage` in the NIF loader's `getTextureImage`, the COLLADA post-load visitor's `addTexture`,
  the scene manager's image reader, `SceneUtil::addEnchantedGlow` and `MWRender::overrideTexture`): cached models held
  7.6 GiB of texels under the PBR replacers. `ImageManager::setModelImages` takes the renderer's
  `Resource::HeaderDeriver`, so a file is keyed where it is read and never read twice. `SceneUtil::getGlowTextureNames`
  lists the glow's sheets for the preparation.
- A model is handed to the renderer where it is loaded, once a template (`SceneManager::setModelDeriver`), so each
  geometry carries its fold.
- What a load states of its entry is counted in the fork's `resource/entrybytes.{hpp,cpp}`, which the four loads call in
  a line each, and what holds memory past its own block states it (`Resource::HeldBytes`): `NifOsg`'s controllers and
  `ParticleColorAffector`, `NifOsg::Emitter` and `SceneUtil::OsgAnimationController` take the interface as a base. Cost:
  some 120 lines over `nifosg/` and `sceneutil/osgacontroller`; a controller or an emitter's part upstream adds states
  nothing until it is given the interface.
- The check `SceneUtil::addLight` marks a light source empty by is a function by name (`SceneUtil::isEmptyOfBody`), so
  the ring stands a lamp as the kind the game's graph makes it.
- The torch search of `MWMechanics::Actors::updateEquippedLight` is a loop of its own in place of `std::find_if`, which
  the release link warned of (`docs/build.md`, "A loop the release link warns of is written by hand"); to be undone when
  LLVM's [#157666](https://github.com/llvm/llvm-project/issues/157666) is.
- `SceneUtil::RigGeometry` and `MorphGeometry` make the two geometries they pose into at their first cull
  (`makePoseGeometries`), and `accept(osg::PrimitiveFunctor&)` reads the source until then: a template, and an instance
  skinned on the device, held two copies of the source for nothing. An instance's first pose allocates.
- `VFS::File::getStat` and `VFS::Manager::getStat`: a file's size and both its times, an archive entry's with its offset
  and size, which a content file's stamp is made of. By its write time alone, a file replaced with that time kept
  answered the record of the one before.
- `GenericResourceManager::mExpiryDelay` an atomic: the main thread sets it while the preloader's worker reads it.

**The navigator** (`docs/navigator.md`), whose decisions and refusals stand there:

- `components/detournavigator` is `components/nav`, a folder for each part, and its namespace `Nav`, with the tests and
  the benchmark beside it, and is rebuilt there. Upstream's files that hold behaviour stay off the kept-deleted list, so
  a fix of theirs arrives as a conflict and is carried over by hand. Cost: an upstream change to one of
  its files reaches it through git's rename detection until the file is rewritten, and conflicts from then on; a new
  file of upstream's arrives in the old folder and is carried over by hand.
- Its tile cache is the one the models and images stand in (`Nav::TileCache` over `Resource::BudgetedObjectCache`), under
  the caches' byte budget and yielding first, and `navmeshtilescache` and `[Navigator] max nav mesh tiles cache size` are
  gone. It keeps a place's tiles as one, under the tile store's `ContentStore::Key` in place of `RecastMeshData`, and
  the F3 screen's `NavMesh` rows count packs of tiles in `components/resource/stats.cpp`. Upstream's `releaseItem`
  lowers an item's use count outside the lock, where a tile in use can be filed free.
- Its tiles in the content store (`Nav::TileStore`) in place of the SQLite database, which leaves the
  build. A tile is keyed on its triangles and water, so `MeshSource` and `ObjectTransform` go. `[Navigator]` loses
  `write to navmeshdb` and `max navmeshdb file size`, and Recast and
  Detour are the navigator's own code (`components/nav/polygons`, `components/nav/graph`), without their line of
  `extern/CMakeLists.txt`. Cost: a conflict with every
  upstream change to the database worker, the input serialization and `Scene::addObject`.
- `openmw-navmeshtool`, its protocol, its generator and the launcher's Navigation Mesh Cache tab are gone, as the game
  prepares its content itself. Cost: the kept-deleted list takes upstream's changes to the tool, and a change to that
  part of `datafilespage` conflicts.
- The dumps of a tile's ground and of the mesh to files are gone, with their six settings in `[Navigator]`: the overlay
  shows both where they lie. Cost: an upstream change to `writeToFile` or to one of its callers.
- What is kept: a tile that holds what moved never is (`TileGeometry::mHoldsMoved`), and every other is, one of
  `ChangeType::update` too, where upstream neither asks its database for a changed tile nor writes one. Upstream's test
  `post_for_update_change_type_should_not_update_cache` expects the hit under a new name.
- The scene, the schedule and the mesh are the fork's (`Nav::Scene`, `Nav::TileSchedule`, `Nav::NavMesh`), and
  `Navigator` is one class that may be off, with no stub. Gone, with their tests: `asyncnavmeshupdater`,
  `navmeshmanager`, `navigatorimpl`, `navigatorstub`, `navmeshcacheitem`, `navmeshtileview`,
  `tilecachedrecastmeshmanager`, `recastmeshbuilder`, `recastmeshobject`, `recastmesh`, `offmeshconnectionsmanager`,
  `gettilespositions` and what they alone used. `mwworld/scene`, `World`, both overlays and the pathfinder's callers use
  the new calls: a change to the scene goes through `Nav::SceneEdit`, and a wait through `Loading::awaitOnScreen`. The
  profiler's `NavMesh` figures have new names. Cost: an upstream change to any of those files is a conflict on a deleted
  file and is carried over by hand, and one to the navigator's calls in `mwworld/scene.cpp` or `worldimp.cpp` conflicts.
- Mended with it, each a candidate for upstream: land is cut along physics' diagonals, which moves three heights the
  integration tests expect; the mesh asks for no more tiles than it has room for; an interior's water covers all of it,
  where it covered a quarter of the plane; a change that came while a tile's triangles were made is no longer lost; the
  water of an ESM4 worldspace's cells is as wide as they are, where it was a Morrowind cell's; `mwrender/pathgrid.hpp`
  loses a declaration nothing used.
- Each folder of the navigator is a library of its own (`openmw_add_library`), and `openmw-components` stands over its
  `types` alone and links no Recast. Cost: an upstream change to its list in `components/CMakeLists.txt` conflicts.
- What draws the mesh and its ground stands beside the navigator (`components/nav/debugdraw`): `sceneutil/navmesh`,
  `sceneutil/recastmesh` and `sceneutil/detourdebugdraw`, moved as they were. `mwworld/navigatorsettings` reads the
  player's settings for it. Cost: an upstream change to one of the moved files follows it by git's rename detection.
- A tile is built in stages over plain values (`components/nav/tile`): `setGround`, `fillVoxels`, `buildPolygons`,
  `makeTileBytes`. `makenavmesh`, `preparednavmeshdata`, `recast`, `navmeshdata` and `serialization` are gone, with the
  tests' `generate.hpp`. One voxel field serves every size, and a tile is one checked block (`TileMesh`) in memory and
  on disk. Ground is laid out from the tile's own corner with its bottom on a whole voxel of the world, so equal ground
  makes equal tiles; heights move by up to a voxel. A walker too wide for a tile's border paths at the widest that fits
  (`toVoxels`), where `isSupportedAgentBounds` let its tiles come apart. A stored tile is drawn like a built one. Cost:
  an upstream change to any of those files arrives as a conflict on a deleted file and is carried over by hand.
- The mesh holds an object where it last rested: `SceneEdit::move` only records, and `SceneEdit::settle`, which
  `World::updateNavigator` calls each step with the time the world ran, moves it once it has rested. Upstream's test
  `update_changed_multiple_times_object_should_delay_navmesh_change` is gone.
- The game says at the add whether an object stands where the content placed it (`Nav::ObjectPlacement`,
  from `MWWorld::getNavigatorPlacement`), through every `addObject` of the navigator and its tests; `MWWorld::CellRef`
  marks its position or scale written (`isPlacedAsMade`), and `LiveCellRefBase::loadImp` keeps the mark over a load.

- Faults mended, each with a test that failed (all candidates for upstream). A tile is made before the mesh is locked
  (`Nav::NavMesh::put`), where a path query waited for Detour's build. An object's avoid area moves with it
  and is forgotten with it: a move took it away, and an area's id outlived its object. A tile Detour refuses is told as
  failed, whatever the reason, and logged. A path's end tolerance is in the game's units (`findPath`), where 1 meant 34
  of them.
- The navigator's threads run at the normal priority, where upstream lowers them to idle (`docs/navigator.md`).
- A path is asked for with one value (`Nav::PathRequest`) and goes into a vector, so `PathFinder` keeps its points in
  one where it had a deque. `Nav::Reach` stands in place of `PathType`. `max nav mesh query nodes` is 65,535 in
  `settings-default.cfg`, for 2,048, as a goal out of reach is known without a search (`docs/navigator.md`). A script's
  `nearby.findPath` to such a goal looks at 1,024 polygons for the nearest place. Cost: a conflict where upstream
  changes a call that builds a path in `mwmechanics`.
- What actors walk through, a shape for the eye or the camera alone, stays out of the navigator where it is a door as
  well, as the bake tool has it. `addObject` in `scene.cpp` decides that alone, and the scene updates and removes every
  object alike: such a door was added, then never updated or removed. The integration suite holds it
  (`a door without collision bars no path`), with two small meshes of its own.
- `ObstacleCheck::update` keeps the way it chose to dodge, where it chose one each time and dropped it, so a stuck actor
  always went left and forward. It takes a position and a speed in place of the actor, which a test can hand it.
- An actor's path is shown by a view that reads the actors (`MWRender::ActorsPaths`), where the AI told the renderer of
  each. `PathFinder` keeps what a path was asked for and how it was found (`PathAnswer`), `findPath` says whether it
  goes over the pathgrid, and `addPointToPath` is `buildStraightPath` or `extendStraightTo`. A fight that ended or a
  path not found left its line standing. Gone: `updateActorPath` and `removeActorPath` of `World` and
  `RenderingManager`, and `sceneutil/agentpath`. Cost: a conflict with an upstream change to those calls in
  `aipackage.cpp` or to `PathFinder::buildPath`.
- An actor's shape and size are asked of `mwphysics/actorshape` (`loadActorShape`, `getActorBounds`), which
  `PhysicsSystem::addActor` and `Actor` worked out for themselves: the harness and the preparation of tiles need the
  size of a creature that stands nowhere. Cost: a conflict where upstream changes either.
- The host says where stores are kept (`EngineHost::getStoresFolder`), and `World` takes that folder, or none, in place
  of the cache path. A harness run told to use a folder of its own wrote the navigator's tiles into the player's.
- What stands in a cell is asked of one place by whoever needs it: `Class::getCollisionType` in place of the
  `insertObjectPhysics` overrides, `mwphysics/objectcollision` for the first half of `PhysicsSystem::addObject`, and
  `mwworld/navigatorcontent` for the ground, the water and the shapes `scene.cpp` put into the navigator. The
  preparation of tiles needs them for a cell that is not loaded. `Class::insertObject` adds to the physics by default,
  so a class overrides it only for more. An outdoor cell of a later game that is not flagged as holding water took it
  into the navigator and left it there; unloading takes out the water of every cell. Cost: a conflict where upstream
  adds a class with collisions of its own, or changes how a cell loads its ground.
- `World::prepareNavigation` makes the navigator, and before it the tiles of the whole world under the loading screen
  (`docs/navigator.md`). `Engine` calls it after `Renderer::prepareContent`, and `World::init` no longer takes Recast's
  log level. Six language files have a label and a note for it. Cost: a conflict where upstream changes how
  `World::init` makes the navigator.
- `components/misc` has the shared runner of batches (`Misc::Job`, `Misc::runInParallel`), which was the ray tracer's,
  so the preparation of tiles runs on it: two names in `components/CMakeLists.txt`.
- `World::setWaterHeight` tells the navigator too, where the water a script raised or lowered left the mesh as it was. A
  candidate for upstream.
- The navmesh overlay paints ground, water, doors, pathgrid links and a tile's border with nothing beyond it each in
  their own colour (`Nav::NavigationColours`), where ground was white and Detour's palette named the rest. A tile's
  group is marked `STATIC`, which lets the ray tracer keep it on the card. Cost: a conflict where upstream changes
  `drawMeshTile`.
- What the navigator shows is one value, `RenderingManager::getNavigationView`, which `togglenavmesh`, `tap` and
  `setnavmeshnumber` set and the harness's keys too. `NavMesh` tells the mesh it draws by the mesh and not by its number
  in the list, which moves when a size comes in, and an actor chosen has its own size's drawn. `AiPackage::lookForPath`
  is the question `pathTo` asked in place, so a path can be shown before it is walked. Cost: a conflict where upstream
  changes that call or `updateNavMesh`.

**Runs that repeat**: two runs of one seed must draw the same frames (`./omw repeat`), and each of these broke it:

- the wind held on a paused frame (`MWWorld::windSpeedAfter`), as upstream holds the thunder;
- `NifOsg::BoxPlacer` drawing from `Misc::Rng` in place of `osgParticle::BoxPlacer`, whose `rand` NVIDIA's driver also
  draws from (`nifloader.cpp`, `sky.cpp`);
- `SceneUtil::CopyRigVisitor` (`attach.cpp`) adding a skinned part's pieces in the order met, not by address (a
  candidate for upstream);
- the optimizer merging drawables and groups whose states hold the same (`LessStateContent`), not only those sharing one
  state object;
- `MWWorld::Scene::CellStoreCollection` a `std::vector` in load order, and `World::getActiveCells` with it (a candidate
  for upstream);
- the scripts' `math.random` seeded where the harness seeds the world (`LuaUtil::LuaState::seedRandom`).

**What a crash report says**:

- `components/crashcatcher` replaced by a Crashpad monitor process, with the keeper `wrapApplication` forks under an
  AppImage (`Crash::keepImageMounted`), since a monitor outlives the pipe that keeps the image mounted.
- Each log line written in one write with its stamp (`DebugOutputBase::write`), as the monitor appends to the log from
  another process.
- The log's streams write into a buffer of ours (`components/debug/logbuffer.hpp`) in place of Boost.Iostreams', which
  handed a long message on in pieces of 4,096 bytes, each short of its first character and with a level of its own.
- A crash note (`Crash::NoteScope`) at `SceneManager::getTemplate`'s load, `StateManager::loadGame`,
  `Scene::changeCellGrid` and `Scene::changeToInteriorCell`; a model's VFS path on its root
  (`Misc::OsgUserValues::sFilePath`).
- `Debug::wrapApplication`'s fatal error box reads `OPENMW_CRASH_DIALOG`, and shows after the error is logged: under a
  harness it waited for a click with nothing in the log.
- `Debug::setupLogging` takes the configured user data folder too, and hands the catcher its `crashes/` there, one
  argument at each program's call: only the game's reports went where the configuration named.
- `Debug::getRecastMaxLogLevel` and `OPENMW_RECAST_MAX_LOG_LEVEL` are gone, with the level `runApplication`, the engine
  and the world handed down: the navigator logs as the rest of the game does, so `OPENMW_DEBUG_LEVEL` shows it.
- The hang watch's limit is a setting, `crash hang seconds` (`settings-default.cfg`, `Settings::GeneralCategory`,
  `apps/openmw/main.cpp`), for a machine whose loads outlast the default.

**What the harness holds of the game** (`OMW::EngineHost`): a sky between two weathers for one update
(`WeatherManager::holdWeather`), a stated game hour (`holdsGameClock`), a script's message box logged rather than shown
(`showsScriptMessageBoxes`), and a saves folder of the run's own (`getSavesFolder`). The clock is placed, either way
(`DateTimeManager::setGameTime`), and the date goes back with it (`setDay`): upstream's moves on alone, and a stop that
ran past midnight is followed by one that stands a day before. And the test support
(`components/testing/util.hpp`, `apps/components_tests/main.cpp`): death tests in the `threadsafe` style for
ThreadSanitizer, a run's folder keyed on the process too, and each test's folder emptied at its start, upstream's two
Lua storage tests writing there.

**The interface**:

- The `[RTX]` settings pages and their translations; the settings window and the launcher offer only what the ray tracer
  honours (`RtxSupportTest`), the rasterizer's pages removed and Distant Land made Distant Objects. The keys stay in
  `settings-default.cfg`, which the rasterizer reads.
- The HDR box in the settings window's Video tab, greyed where the window's display shows none, its row made by moving
  the window border's up seven pixels, and `Hdr` in the six translations. The window takes the renderer whole
  (`MWRender::Renderer::offersHdr`), as the answer changes while it is open.
- The fork's name, OpenMW RTX, in the launcher's and the wizard's titles, their translations and the menu entry.
- The port to SDL3, for the pixel density and display scale a fractionally scaled Wayland desktop sets:
  - `[Video] gamma` is the renderers' own, as SDL3 has no gamma ramp, and `[Video] contrast` goes with it;
  - a controller's buttons are bound by place, and named by the label the pad prints (`SDLUtil::gamepadButtonLabel`);
  - the mouse's relative motion is SDL's own, unscaled by the pixel density (`SDLUtil::packagePointerMotion`);
  - a change of window mode waits for the window to leave fullscreen, and a window holds a display mode in exclusive
    fullscreen alone, never one of a display it left (`SDLUtil::setVideoMode`);
  - a Lua cursor is sized in the frame's pixels (`Presentation::shownScale`);
  - where Wayland refuses relative mode and warps, the pointer goes unwrapped (`InputWrapper::mWarpMovesPointer`);
  - a window's size over its pixel density is rounded, not truncated (`SDLUtil::windowPoints`);
  - a hidden, minimized or occluded window draws nothing and pauses, read from the window's flags
    (`SDLUtil::isWindowShown`), as KWin reports a minimized window occluded (KDE bug 492924);
  - `[Video] window width/height` hold the desktop's unit, and only a restored window's size is stored
    (`SDLUtil::isRestoredSize`), where a size in pixels shrank at every start.
- The fonts rasterized again while the game runs (`docs/interface.md`, "A live scale and font size"):
  `Gui::FontLoader` refits its TrueType fonts in place; every text sub-widget and list is the fork's (`Gui::FontUsers`,
  `Gui::TrackedText`, `Gui::ListBox`) in MyGUI's factories; a book page drops its book on a refit and its owner typesets
  it again; `Gui::InterfaceFonts` owns them all and refits at every layout. The cursor, the windows, the local map and
  the inventory follow the scale, and `[GUI] scaling factor` applies live from a slider (`Gui::SettlingScrollBar`).
- A no-break space is drawn as a space in the game's bitmap fonts (`Gui::FontLoader::loadBitmapFont`): the Russian
  game's font holds a letter in its slot, so a number with its percent sign read "120á".
- `[GUI] font size` read from the fonts' owner alone, held by a source scan: `FontWrapper` goes, a book is typeset at a
  stated size, a window with rows sized by it lays them out again (`WindowBase::refitText`), and `omw/mwui` follows.
- The launcher's look (`docs/look.md`): `Platform::Application` takes a `Platform::Look`, and `Graphite` dresses the
  launcher and the wizard, skipping upstream's Windows dark mode, which the editor keeps. Icons are drawn from Lucide in
  place of Oxygen's PNGs, which leave the tree.
- The launcher's window has no minimum of its own, so Qt holds it to what its pages need; the content selector's game
  file list takes a third of its row and the search field two.
- The launcher's DLSS download, into `getUserLocalDataPath` (`LinuxPath`, `WindowsPath`): NVIDIA's feature library is
  the player's to install, and that folder is writable on every system.
- A Light bolt that strikes no actor lights the surface it struck for the effect's duration
  (`files/data-mw/scripts/omw/surfacelight/`), as the user asked: built-in scripts, no engine code.

**Faults fixed**:

- **A script's reference lookup walked every reference of every loaded cell store**, frames of 288 ms and 1.9 s on the
  handheld (`docs/research/2026-11-17-longest-frames.md`). A loaded `CellStore` keeps its merged refs' id hashes sorted,
  and `hasId`, `search`, `searchConst` and `WorldModel::getAll` ask them first.
- **A reference whose number names a master its plugin does not list is left out at load**: `adjustRefNum`
  (`components/esm3/loadcell.cpp`) took one for the plugin's own, so its object failed to enter the world. Both cell
  readers (`Cell::getNextRef`, `getNextMVRF`) read past it, said.
- **An empty fallback value ended the game at its start** (upstream #9213): `Fallback::validate` refused
  `fallback=Movies_New_Game,`, as a Morrowind.ini with its movies blanked imports.
- **A stick let go in a menu kept turning the camera once the menu closed** (upstream #8863): as the game leaves a menu,
  `InputManager::changeInputMode` has `ControllerManager::catchUpAxes` tell the controls each axis that moved.
- **Alchemy's filter forgot its selection after each potion** (upstream #8143): `AlchemyWindow::updateFilters` puts its
  items back through `Gui::replaceComboBoxItems`, kept beside upstream's own fix, which clears a filter the list no
  longer holds.
- **The launcher dropped from the load order every file no data folder held** (upstream #7300):
  `ContentModel::setContentList` stands such a name as a missing file.
- **A murder no one saw was charged, and a killing blow was an assault besides** (upstream #8818), where Morrowind.exe
  charges neither ([UESP](https://en.uesp.net/wiki/Morrowind:Crime)): `commitCrime` wants a witness who sees it, and
  `Npc::onHit` has the victim react once it has taken the blow. The integration suite holds both. Upstream's own fix
  (a `lethalHit` the victim does not report) stands beside it: `commitCrime` still charges no assault for a blow that
  killed, a witness's included, and gives the victim the crime ID upstream gives an assaulted one. Its `lethalHit` is
  kept as upstream wrote it, though it never arrives true: a blow that kills leaves the victim dead before
  `actorAttacked` runs, and `commitCrime` returns before reading it.
- **A digit typed on the keypad also moved the slider under the pointer** (upstream #8552): `SDLUtil::typesText` says
  what key types text in `KeyboardManager::keyPressed`, the keypad's digits and characters past ASCII included.
- **A key's `symbol` in Lua was a stray byte past ASCII, and nothing past Latin-1**: `SDLUtil::keySymbol` spells the
  character in UTF-8 (`inputbindings.cpp`).
- **The mouse's motion over a loading screen, a movie or a blocking message box came out as one frame's**:
  `InputManager::update` has `MouseManager::takeFrameMotion` read SDL's sum on every update, where
  `MouseManager::update` read it only while controls were on.
- **Far from the world's origin a body walked on a float's grid, and at a speed rounded to it** (upstream #4175,
  `docs/research/2026-12-05-a-far-land-on-a-float-grid.md`): a place is a double from `ActorFrameData::mPosition` and
  `ProjectileFrameData::mPosition` through the solver, the tracer and the stepper, `PtrHolder`, `World::moveObject` and
  `RenderingManager::moveObject` to `SceneUtil::PositionAttitudeTransform::_position`, and narrows once, into
  `ESM::Position`; `Misc::Convert::toBullet` takes a `Vec3d`. `interpolateMovements` adds the step scaled, where two
  float weights fell short of one. Cost: also a conflict with upstream's move from OSG's vectors to glm's (upstream
  !5795); `SceneUtil::writeScene` writes a node's position as doubles.
- **An object a script moved by an offset moved at a pace rounded to a float's grid, and far from the world's origin
  might not move** (the same note): `RefData` owns the place in doubles (`getWorldPosition`, `setWorldPosition`) and
  narrows its record's position from it in that one setter; `World::moveObject`, `moveObjectBy`, `rotateObject`,
  `SetPos` and the physics' `Object` and `Actor` go by it.
- **A world position has a type of its own on its way from the physics to the scene node** (`docs/scene.md`, "A
  world position is `Misc::WorldPosition`"), as an `osg::Vec3d` becomes a `Vec3f` with no line saying so: `PtrHolder`,
  `interpolateMovements`, `PhysicsSystem::mActorsPositions`, `RefData` and both `moveObject`s take and return it. Cost:
  an upstream call of `moveObject` that arrives in a merge takes the wrapping, `Misc::WorldPosition(pos.asVec3())`.
- **Standing a reference on the ground put its x and y back on its record's floats, and a strike on the water came
  through the seam as floats**: `World::adjustPosition` replaces the height alone, and both `traceDown`s and
  `RenderingManager::emitWaterRipple` take a `Misc::WorldPosition`.
- **The log's listener was replaced with no lock while other threads logged through it** (`docs/architecture.md`, "The
  log's listener is assigned under the log's own lock"): `Debug::setLogListener` assigns under `Debug::lockLog`.
- **An actor that walked between two loaded cells stopped ringing the water once the cell it left unloaded**
  (`docs/architecture.md`, "Who rings the water is decided above the seam and carried by the frame"):
  `RenderingManager`'s emitter calls, `updatePtr` among them, tell the game's own list (`MWRender::WaterWakes`), and the
  rasterizer presses the frame's rings through `Water::emitRipple`.
- `Files::LinuxPath` took a failed `read_symlink` for the executable's path.
- `SettingsFileParser::saveSettingsFile` and `StateManager::saveGame` wrote in place, so a crash or a full disk left
  part of either: both write through `Platform::writeWhole`, synced.
- `SDLUtil::InputWrapper` logged an event type in hex without `std::dec`, which left every later number in hex.
- `CSVRender::SceneWidget`'s background gradient gave its colours an alpha of 1 of 255: opaque now.
- `openmw_settings_window.layout` gave `ScriptBox` its `name` twice, which an XML parser refuses.
- `openmw_mainmenu.layout` held the version text to 280 units, which cut it at a larger font: it spans the screen.
- OSG's COLLADA reader was handed a stream it parses as a C string, past the model into the heap: a nought now ends the
  bytes. A COLLADA rig is copied with its state set shared, where a deep copy read past a block-compressed image's
  buffer on Windows.
- `GetMasserPhase` and `GetSecundaPhase` read a new moon until the sky dome existed; they read the date's phase
  (`WeatherManager::getMoonPhase`).
- The void reset in `Scene::playerMoved` measured against a point every interior lowered and no moved object changed:
  `MWWorld::LowestPoints` holds the active interior's, and `PhysicsSystem::updateScale` scales at once.
- The cell preloader missed what inserting an actor builds: `Npc::getModelsToPreload` lists an unmet NPC's worn parts,
  and `CreatureLevList::getModelsToPreload` every creature the list may spawn.
- The launcher wrote its shown language's encoding over `openmw.cfg`'s at every Play: it shows a language that reads the
  game's encoding (`Config::languageForEncoding`).
- `Scene::addPostponedPhysicsObjects` gave a script's placed object physics and no navmesh place; it takes `addObject`.
- `SceneUtil::registerSerializers` is called by `SceneManager` as it is made, without `skipGeometry`: the game read
  `SceneUtil::Material` models without the wrapper the editor alone registered.
- `RenderingManager::getFieldOfView` returned the override flag, 1°, wherever a field of view was overridden; the local
  map's view is built in double, as the ray tracer reads it.
- A post-processing integer is held to `int`'s range before conversion (`fx::Lexer::scanNumber`): Clang folded the check
  after it away.
- `Misc::StringUtils::toNumeric` refuses `inf` and `nan`, and reads floats by `from_chars` alone: upstream's stream for
  Clang read `1.5x` and `0x10` otherwise.
- `extern/Base64` and `extern/smhasher` are gone: `Misc::decodeBase64` refuses what is no Base64, where a byte past 127
  was read outside the table, and `Misc::murmurHash3` makes the same digests. `Settings::SettingsFileParser` and
  `Files::getHash`, which adds to a `Misc::HashState`, call them.
- **A sky that ended while it rained or snowed was never freed**: `UnderwaterSwitchCallback` (`skyutil.hpp`) names the
  camera-relative transform by a plain pointer, as it hangs on that transform's children and held it in a cycle.
- **The wizard wrote wherever an archive named**: `UnshieldWorker::extractFile` joined the archive's names to the folder
  it unpacks to, a `..` or a root among them. `Files::pathInside` places each file and refuses one that leads out, which
  ends the extraction, as unshield's own program does. Cost: a conflict where upstream changes how it builds its paths.
- **`BSAFile::addFile` ruined the archive, or never returned**: it took the size of a stream that had failed, listed the
  entry before its bytes were written, cut an offset past 4 GiB short, and moved an empty entry for ever. It settles
  every entry's place before it writes, refuses what an entry cannot say, and lists an entry once its bytes are in the
  file. Cost: a conflict where upstream changes `addFile`.
- `components/stereo/multiview.cpp`'s `sMultiview`, written and never read, goes, as Clang's warning stopped the build.

**One standard for the tree**, upstream's code held as the fork's. `omw merge-file`, the merge driver, lays out and
rewrites both sides of a merge first, so a conflict stays where the edits overlap:

- One set of warnings on every compiler (`cmake/Checks.cmake`), with the hunks that keep upstream's code clean, the
  `extern/sol3` patches included: each implicit conversion is a `static_cast`, and each case that fell into `default`
  ends in a `break`.
- The layout of every C++ and CMake file, and LF on every clone (`docs/build.md`, "Formatting").
- `.clang-tidy` (`omw tidy`) over upstream's code as over the fork's, each check whole or refused with its reason in the
  file; upstream's `.clang-tidy` is replaced, its naming kept. Past the mechanical: members and enums given a zero
  (`ESM::AI_None`, `ESM::ActiveSpells::Flag_None`), flag enums typed `std::uint32_t`, `pthread_sigmask` for
  `sigprocmask`, `Platform::userHome` for `getpwuid`, `openmw-iniimporter` without its own `wmain`, and
  `Misc::ScalableIcon`'s copy registered as the original is; and for `std::ranges`, whose algorithms take a projection,
  the comparators of one use gone (`LessByXY`, `NavMesh::LessByTilePosition`, `LessById`'s by text). Cost: also upstream
  code a merge brings that the checks refuse, which `omw tidy` names.
- Every header guarded by `#pragma once`, but those GLSL reads (`portable.h`), written by `omw format` and held by `omw
  lint pragmas`. Cost: also a header upstream adds with a guard of another shape, which the lint names.
- Every conditional the pinned set and the compiler floors decide, unwrapped or deleted: older FFmpeg, Bullet, Qt and
  MSVC, 32-bit Windows, GCC's workarounds, and the rasterizer's multiview, GLES and OSG 3.6.5 branches.
  `OPENMW_USE_UNSHIELD` is `0` or `1` on every build, read into `Wizard::sInstallsFromDisc`.
- `Wizard::UnshieldWorker`'s three loops over a cabinet's files count in `std::int32_t`, as unshield 1.7.0 states a
  group's first and last file, which were unsigned before.
- Macros a function or a template does. The vendored OpenAL Soft headers go for the set's, and the GL enum fallbacks for
  Khronos's `<GL/glext.h>`.
- Includes in AGENTS.md's five blocks, and every quoted path of another folder spelled from the root, written by `omw
  format`.
- `mwgui/layout.hpp` and `widgets/list.cpp` include `<cassert>` and `mwgui/mapwindow.hpp` `<set>`, which MyGUI 3.5's
  headers no longer bring them: upstream's !5962 does the same.
- Every integer type as `<cstdint>`'s fixed widths, `std::`-qualified, written by `omw format`; each `long` chosen by
  hand, so the Lua `seek` offset is `std::int64_t` on Windows too. The launcher's skip-menu box is connected by member,
  where Qt matched a name that did not exist.
- No system branch outside `components/platform`: the calendar, the idle thread priority, the console and the
  executable's suffix go through it; `Files::LinuxPath` and `Files::WindowsPath` are one `Files::TargetPath`; `WinMain`
  and AMD's export stand in `mainwin32.cpp`, both entries running `OMW::runGame`.

**The build** (`docs/build.md`). Cost: a conflict with every upstream change to a CMake list, an option, a found package
or the install, which the merge places in this layout:

- `CMakePresets.json` and CMake 4.4 at least; the top-level `CMakeLists.txt` split by responsibility
  (`cmake/Options.cmake`, `Dependencies.cmake`, `Install.cmake`, `Flags.cmake`, `extern/`, `files/`, `files/lang/`).
- Every library from the static vcpkg set, in place of the system's on Linux and upstream's prebuilt set on Windows
  (`CI/deps_versions.msvc.sh` goes): the finders the set replaces go, with `CheckBulletPrecision` and
  `CheckLuaCustomAllocator`. OSG's plugins link static, registered in one generated file (`osgplugins.cpp.in`), so
  `Misc::checkRequiredOSGPluginsArePresent` goes.
- AlmaLinux 8 for CI's Linux builds, the set and the release image (`env/install_almalinux_deps.sh`); Ubuntu for a desk
  and the tsan job (`env/install_ubuntu_deps.sh`, with `install_debian_deps.sh` folded in).
- `openmw-components` and `openmw-components-qt`, every app, test and benchmark naming its files in `target_sources`
  lists, in place of the stem macros (`add_component_dir`, `add_openmw_dir`, `opencs_units`, `openmw_add_test`),
  `file(GLOB)` and the hand-made unity build. `openmw-lib` is an object library.
- `openmw-components` links privately what none of its headers includes (lz4, zlib, `dxgi`,
  `shlwapi`), so a program that includes one names it. The fork's `components/sky` and `components/dlss` are libraries
  of their own, held by the fork's graph, and `openmw-lib` and the launcher name the one each reads.
- `components-tests` links SDL ahead of Qt (`apps/components_tests/CMakeLists.txt`): each static library defines
  Wayland's colour management tables, and with Qt's version 1 linked SDL's Wayland driver crashed at its start under a
  compositor that sends version 2's event.
- Every setting on a target, in place of directory-wide includes, definitions and options.
- Every option and cache entry named `OPENMW_*` (`BUILD_OPENMW` is `OPENMW_BUILD_GAME`).
- One build in place of upstream's switches, each configuration's flags in `cmake/Flags.cmake`, `RelWithDebInfo` and
  `Release` alone. Gone: every `OPENMW_BUILD_*`, plain Lua, the system's TinyXML, coverage, precompiled headers, the
  system-install layout, multi-config generators, CPack, NSIS and `vcredist`. One Windows manifest for every program
  (`files/windows/openmw.manifest`).
- Dead or constant CMake gone, `cmake/OpenMWMacros.cmake` and `CMAKE_MODULE_PATH` with it.
- The version filled once, from Git: a build needs a clone. A build names itself `OpenMW-RTX <release>` over `based on
  OpenMW <version> (<upstream commit>)` (`Version::getOpenmwVersionDescription`), and the help links
  (`Version::getDocumentationUrl`) name upstream's `latest` documentation, as upstream publishes none for a release of
  the fork's.
- `extern/`'s vendored projects as the tree's own targets, their warnings off from the directory's flags.
- The test binaries' `-Og` an interface target; the test binaries' shared support an object library beside its headers in
  `components/testing`, a line of the top-level list, which `openmw-tests` links too; the fork's tests of upstream's
  folders in upstream's list (`apps/components_tests/CMakeLists.txt`), not in a second one for the same
  folders; CTest runs each benchmark's dry run in place of CI's step.
- `omw translations [--purge]` in place of the `translations` and `purge-obsolete-translations` targets.
- The install in `cmake/Install.cmake`: a portable folder of the programs, the licences and what they read at run time,
  without the rasterizer's shaders, the developer's files, the PDBs or the AppStream metadata
  (`files/openmw.appdata.xml`, kept deleted).

**Out of the tree**:

- GitLab's pipeline, macOS and Android: their files, scripts and every `APPLE`, `__APPLE__`, `Q_OS_MAC` and `ANDROID`
  branch; with them the from-source and static builds of OSG, MyGUI, Bullet and ICU, and the FreeBSD, OpenBSD and MinGW
  branches. `omw integration` pins the example suite's revision, which `upstream.yml` copies from upstream's pipeline.
  Cost: also a conflict with every upstream change inside such a branch of a kept file.
- `docker/`, upstream's Ubuntu build, which cannot build through `omw`.
- **OpenMW-CS and the console tools** (`bsatool`, `esmtool`, `niftest`, `openmw-bulletobjecttool`,
  `openmw-essimporter`), with their tests, `extern/osgQt` and what only they read in `components/`: the editor held a
  third of the merges that conflicted, and upstream's own edits the same content. `Settings::Manager::load` takes no
  switch for the editor's settings, and `SettingsFileParser` and the launcher name none of its files. Cost: the player
  imports no save of the original game, and a conflict where upstream edits `load` beside the branches.
- Upstream's project files with no use here: `.resubmitted_merge_requests.txt`, `.readthedocs.yaml`, `CONTRIBUTING.md`
  and `CODESTYLE.md` (the fork's rules are `AGENTS.md`), the Teal declarations and size scripts GitLab ran,
  `osg_stats.py` and `HOWTO-benchmark.md`; upstream's `docs/` and `manual/`. `docs/` holds the fork's own.

**The fork's own files**: `README.md`; `env/`, upstream's `CI/` renamed for what it holds; the workflows; the root
tooling; and `AUTHORS.md` rewritten as Markdown, the fork's section first, no name dropped, where a merge adds an
upstream name to its list.
