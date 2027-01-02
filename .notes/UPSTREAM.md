# Upstream changes

What the fork changes in upstream's code and keeps, each with its reason. `AGENTS.md`'s first rule says when upstream
code may change; a change is added here as it is made. How a system works stands in its design document, not here.

Every change costs a conflict where upstream edits the same lines, so an item states only a cost past that. Upstream's
edit to a path `.github/kept-deleted.txt` lists is dropped by the merge (`upstream.yml`). One to a file
the fork moved lands where it moved it (`omw upstream-merge`), and one to a file deleted here that git finds under no
other name is a conflict, carried over by hand. `./omw upstream-diff [path...]` shows what the fork changed, without the
layout.

## The seam

`MWRender::Renderer`, which both renderers stand behind, so the game owns no OpenSceneGraph viewer. A conflict here
resolves by keeping the seam.

- `OMW::Engine` loses its window, viewer, `Stereo::Manager`, `Resource::Profiler`, `StatsHandler` and
  `OPENMW_OSG_STATS_FILE`: the renderer owns the window and paces the loop (`Renderer::openFrame`). The `StartupScreen`
  goes with them (`files/logo/`, `files/shaders/compatibility/logo.vert` and `files/shaders/compatibility/logo.frag`,
  kept deleted).
- The engine always has a host, which makes the renderer (`EngineHost::createRenderer`; the played game's is
  `MWRender::PlayedHost`), so `openmw-lib` names none and the ray tracer's game side is a library over it.
- `World::init`, `RenderingManager` and `WindowManager` take the `Renderer`. `SDLUtil::InputWrapper` takes a
  `SDLUtil::GraphicsListener`, so a key the renderer declines (F3, F4) is told to the player.
- `CharacterPreview`, `LocalMap` and `GlobalMap` stand on the renderer's `OffscreenView` and `MapOverlay`, the loading
  screen on `Renderer::renderLoadingFrame`, MyGUI on `MyGUIPlatform::GuiRenderManager`, and `VideoWidget` on
  `MyGUIPlatform::shareTexture`.
- The console, Lua and F2 ask `Renderer::support` before they toggle what does nothing. A script's post-processing
  shader loads by name and draws nothing where the renderer has no chain.
- `WeatherManager` settles a `MWRender::SkyState` that both renderers read, in place of setting the rasterizer's sky.

## How the game is doing

- **`main` makes the `Vitals::Board` and the constructors pass it on** (`docs/vitals.md`), as they do the threads:
  `OMW::Engine`, `Resource::ResourceSystem`, `MWWorld::World`, `MWPhysics::PhysicsSystem`, `MWLua::LuaManager`,
  `LuaUtil::LuaState`, `MWScript::ScriptManager` and `MWState::StateManager` take it. Cost: a conflict where upstream
  changes one of those calls.
- A script's failure is raised by its name where it is caught. The Lua handlers of a frame and of an event logged for
  themselves, and go through `ScriptsContainer::printError` now, so their log lines read `failed: ` and not `failed. `.
- `PhysicsTaskScheduler::applyQueuedMovements` returns how many steps were due and taken, which only its log knew.
- The stages of a frame report through `Debug::FrameStats` as upstream's do, and `OMW::StageFigures` stands in place of
  the class that wrote to OpenSceneGraph's statistics alone. It still hands them on while the overlay is shown.
- The log counts each line into the board beside its listener (`Startup::LogCounting`).
- `SceneUtil::WorkQueue` keeps when each item was asked for and notes how long it lay there, and its work and the
  physics's are noted as turns: a cell that comes late lay in that queue.

## Lua's garbage

- **The scripts' garbage is collected by steps alone, beside the frame and not within an update** (`LuaUtil::Collector`).
  Upstream's steps left Lua to go on collecting at the next allocation, and the frame waits for the update: at a cell
  crossing three quarters of a 19 ms wait was that. A step now puts Lua's own collecting off until the heap has doubled,
  a cycle begins once it grew by a quarter, and `Worker` goes on from the update's end, while the frame is drawn. Cost:
  the heap may stand at twice what is kept, Lua's own default.

## Who starts a thread

- **`main` makes the `Threads::ThreadSystem` and the constructors pass it on** (`docs/architecture.md`, "Threads"):
  `OMW::Engine`, `MWWorld::World`, `Resource::ResourceSystem`, `MWGui::WindowManager`, `MWSound::SoundManager`,
  `MWPhysics::PhysicsSystem`, `MWLua::Worker` and `SceneUtil::WorkQueue` take it first, and start upstream's threads
  through it, each by a name. Cost: a conflict where upstream changes one of those calls.
- The menu's background video stops by its thread's stop token. Upstream's plain `bool`, which the main thread wrote
  while the video's thread read it, was a data race.
- **Every lock is a named `Mutex` and every wait a `Condition`** (`components/common/locking`), so a wait asks again at
  a wake. Upstream's `PhysicsTaskScheduler` and the screenshot's callback asked once, and a spurious wake let the main
  thread go on while the physics' workers still moved bodies. Cost: a conflict where upstream adds or renames a lock.

## Who reaches a file

- **`main` makes the `Disk::FileSystem` and the constructors pass it on** (`docs/architecture.md`, "Files"):
  the game's managers and windows that read or write, the configuration, the settings, the archives, the content readers
  and the launcher's pages take it. Cost: a conflict where upstream changes one of those constructors or calls one.
- **A content file, a loose file and an archive are read by position through `Files::openConstrainedFileStream`**, in
  place of `openBinaryInputFileStream`, and a read the system refuses is thrown to the reader.
- **`ESMReader::restoreContext` moves within the open file, and `openAt` opens the file first.** A reader of a save or a
  record never opens one, and needs nothing to open it with.
- **The land store keeps each content file with land open and lends it** (`Store<ESM::Land>::fileOf`), where
  `ESM::Land` opened it by name for each cell. `ESM::LandData` and `LandObject` take the file beside the land, and a
  land past the end of a file cut short since is an error and not a flat sea.
- **A settings file that stands and cannot be read stops the start, and is not written over by a save.** Upstream takes
  it for an empty one.
- **The Lua storage, the shader settings and the console's history are written whole, and not at all over a file that
  would not be read.** A shader settings file that is not there is no longer made by asking for it. The history's file is
  read and cut down in `mwgui/consolehistory.cpp`, where a test reaches it. Lua storage whose folder could not be
  synced says that it was saved.
- **What upstream wrote through a stream is made in memory and written at once**: screenshots, the exported scene, the
  fonts' pictures. One that fails leaves no cut file.
- `Version::checkResourcesVersion` judges the version file's text, which the engine reads.
- `ESM4::Reader`'s openers that no caller had are gone.

## The rasterizer's picture

- The optimizer merges in child order, not address order.
- An exterior map tile keeps its land where the quad tree has not built the chunk yet.
- `[Video] resolution x/y` is what both renderers draw at, scaled into the window (`Framing::Presentation`). An upstream
  settings file's window size moves to the window at the first start; `Settings::Manager::load` runs its migrations on
  every config folder's file, as the harness reads the player's under its own.

## Rules both renderers read

Moved out of the rasterizer's code, so the two cannot part:

- the cloud shell's and the star dome's fade, the sky's clocks (`components/sky`, with `Precipitation` split from
  `SkyManager`), and the moon's phase, continuous in game time (`MoonModel::phaseEighths`);
- the ripples', the sea's and the grass's (`ripplerules.hpp`, `searules.hpp`, `groundcoverdensity.hpp`);
- the auto normal and specular maps: `SceneManager::setAutoMaps` in place of five pattern setters. Upstream's loaders
  attach the maps; `components/shader/automaps` is the fork's;
- the reference walk of `ObjectPaging` (`visitESM3References`, `visitESM4References`);
- the terrain storage's making (`makeTerrainStorage`), so the content's preparation asks for the game's ground maps.

## What the ray tracer reads of the game

Accessors, stamps and hooks on state upstream already keeps:

- **Accessors**: `Terrain::World::getActiveGrid`; `LightController`'s type and colour; `LightSource`'s controller,
  radius and const light; `RigGeometry`'s skeleton, influences, bones and skin matrix; `Skeleton::markReached`;
  `PaintedTexture` and `ImageRegion`; `Animation`'s glow; `World::getStormDirection`; the projection's offset;
  `Precipitation::isShown`; `StateSetUpdater::getGeneration`; the textures and slot of `GlowUpdater` and
  `FlipController`, as the mirror holds every frame of a flipbook ahead of its turn.
- **Stamps**: `SceneUtil::StableIdentity` on each cell and reference root, which tells roots apart without addresses;
  `LampBody` on a light's group, whose model adds no glow its light delivers; `EmbeddedImage` on an image inside a NIF,
  which has no file to key by; `SceneUtil::isEmptyOfBody`, the check `addLight` marks an empty light by.
- **The crosshair poses what it meets** (`Renderer::poseForIntersection`): the ray tracer culls no world, so it met
  every actor in its bind pose.
- **Scripted stages the game keeps down stay down in the distance** (`MWScript::VisibilityGates`). `~Engine` joins the
  Lua worker and drops the world before the script manager, which the gates are marked through.
- **The histories hear a jump and a cut**: a reference placed outright (`notifyJumped`), a rest, a wait, a teleport, and
  a clock moved a quarter of an hour past the frame's step (`MWWorld::HourWatch`).
- **The world is asked to stand whole where the cells change** (`Renderer::standWhole`), so nothing pops in: after a
  grid change a walk requested, after `changePlayerCell`, and before an interior fades in.
- `LocalMap::requestMap` asks again for a tile the renderer gave up.
- `LightSource`'s copy takes the source radius and its own controller, not the original's.
- **The content is prepared under the loading screen** (`Renderer::prepareContent`), minutes for a large mod list: with
  it `ESMTerrain::Storage::getLayerInfo` public, `begin` and `end` on the land textures' store, the listener's note
  (`Loading::Listener::setNote`) and its label in six languages.
- **A load inside another divides its share of the bar** (`Loading::SequenceStack`), so the bar never goes back, and
  `Listener::setStages` says so.
  `LoadingScreen` keeps no progress of its own, and `saveGame` and `loadGame` set their range and label once their load
  is open.
- **All of the start's work is one table under one loading screen** (`Engine::load`), the save on the command line or a
  new game included, and both logos play after it (`Engine::openMainMenu`). Each step filled a bar of its own, and the
  company's logo stood before a loading screen and the game's after it. Content files share one bar in
  `World::loadContentFiles` and in `EsmLoader`'s `shallowLoad`. A quit asked under the screen no longer loads the save
  or a new game first.
- **The window is shown with the loading screen's first picture** (`Engine::load`, `Renderer::showWindow`), and
  `LoadingScreen::mLastRenderTime` starts before any time there is. At nought, a low frame-rate limit held the first
  draw back, and the window stood empty through the whole load.
- **A loading screen with no splash picture is black** (`LoadingScreen::changeWallpaper`). It was see-through, and the
  HUD showed behind it once a start into a new game left the loading screen's mode.
- **A cell change is one load, the navigator's wait inside it** (`Scene::awaitChangedWorld`). `Scene::mCellLoaded` and
  its two calls go, by which `World::update` waited a frame later, after a new game's video. An interior's change tells
  the navigator of its cell itself, as an exterior's did.
- **A cell's water is set in physics before its objects are inserted** (`Scene::loadCell`). A door's path links are
  placed by a ray that also meets water, which was still the water of the cell the player came from: links hung in the
  air or stood on the floor by where they came from.
- **A door's path links are placed once every cell stands, and again with any change to the scene**
  (`Scene::updateNavigator`, out of `addObject`), which every update of the navigator goes through. A door near a cell's
  border met no ground past it where the next cell loaded later, and water or a floor that a script moved or took away
  left the links where it was.
- `SceneManager::setModelPrograms`, so a renderer that compiles no GLSL loads models without programs; `letGo` and
  `removeFromCache`, so the preparation lets a model go with the last job that reads it.
- `components/settings`, the launcher and the settings window name the upscaler's choice and mode out of
  `components/upscaling`, a library that links nothing back.
- **A chunk's positions are filled without its normals** (`Terrain::Storage::fillPositions`, which `fillVertexBuffers`
  starts with). A ray cast's ground needs no more, and the normals along a cell's border read the neighbours' land
  records from the disk, on the frame's thread as the cell stood.
- Both grounds agree on the terrain's height, solved in double. `Platform::init` tunes the heap too.
  `components/platform/filestdio.cpp`, for a system the fork does not build for, is deleted.

## How content is loaded

`docs/content.md` and `docs/memory.md`. Kept in the fork rather than offered; a merge that touches
`components/resource`, `bsa`, `files` or `platform/file*` resolves against it.

- **What is read from files is cached under one byte budget, least recently used first** (`Resource::CacheBudget`,
  `BudgetedObjectCache`), in place of `cache expiry delay`. Each load states its bytes (`resource/entrybytes`), and what
  holds memory of its own says so (`Resource::HeldBytes`). Cost: a controller or an emitter's part upstream adds states
  nothing until it is given the interface.
- **The land and the last four file managers stand under it too** (`LandManager`, `BgsmFileManager`, `SptFileManager`,
  `FgFileManager`, `AnimBlendRulesManager`), and `GenericResourceManager` loses its file system, which
  `GenericBudgetedResourceManager` holds. Kept by time, a land was read from its content file each time it was asked for
  again after five seconds.
- **`LandManager` is the world's, in `mwworld`** (`World::getLandManager`), where `TerrainStorage` made its own, and the
  scene, the preloader, the navigation mesh's preparation and Lua's `getTextureAt` ask it. `ESM::Land` loses
  `getLandData`, `unloadData` and `isDataLoaded`: the first read a land into the record past the cache, and the others
  served it. `World` takes the resource system by reference, as it makes the cache with it.
- **One load a key in flight** (`getOrLoad`): two threads that missed one model both loaded it.
- **An archive is opened once and read by position** (`Platform::File::readAt`), where each entry opened it again.
  `read`, `seek`, `tell` and `SeekType` go, as nothing calls them. `ConstrainedFileStreamBuf` reads a large request
  straight into the caller's memory. `Platform::File` throws `std::system_error` on Windows too.
- **No model is read whole for a hash before it is parsed**: the hash's one reader was the navmesh database. Its fields
  stand as upstream declares them, empty, as every merge would bring them back.
- **A model's texture holds the file's header and not its texels where the renderer reads texels itself**
  (`ImageManager::getModelImage`): cached models held 7.6 GiB of them under the PBR replacers.
- **A model is handed to the renderer once, where it is loaded** (`SceneManager::setModelDeriver`), so each geometry
  carries its fold.
- **A preload is a guess, and is skipped while the caches stand past their budget** (`CellPreloader::admitsPreload`).
  The preloader tells the renderer each model it loaded (`Renderer::notePreloaded`). `isTerrainLoaded` reads the
  resource system's expiry delay, as a budgeted manager has none and every crossing preloaded the terrain again.
- **A rig and a morph make the geometry they pose into at their first cull**: a template, and an instance skinned on the
  device, held two copies of the source for nothing.
- `VFS::File::getStat`: a file's size and both its times, which a content file's stamp is made of. By its write time
  alone, a file replaced with that time kept answered the old record.
- `GenericResourceManager::mExpiryDelay` is atomic: the preloader's worker reads what the main thread sets.
- `Actors::updateEquippedLight` searches by a loop of its own, which the release link does not warn of
  (`docs/build.md`), until LLVM's [#157666](https://github.com/llvm/llvm-project/issues/157666) is fixed.
- `ESMReader` reads through a window of the file (`Files::WindowedStream`), as a stream asked for each field of four
  bytes took a quarter of the content's reading. A string past the end of the file ends with it, in place of holding
  what the string before it left.
- **The references are read once, into one table** (`ESM::CellReferences`, `components/cellreferences`), which
  `ESMStore` owns and `Store<ESM::Cell>` fills as it reads. The cells in play, the counts, the marks on keys and
  `ObjectPaging` read it, where each read the files again by a rule of its own. Gone: `Cell::mMovedRefs`, `mLeasedRefs`,
  `postLoad`, `MovedCellRefTracker`, `readRefs`, `getRefCount`, `getRefCells`, `CellRefList::remove`, and the readers a
  `CellStore` held. A move into a room (`MVRF` with `CNAM`) is read, where it ended the reading of its cell.
- A line of a deleted topic is left out in `ESMStore::load`, where it went to the topic before it, or to freed memory
  where that was the one deleted.
- The local map's pictures and fog stand in a layer widget each (`LocalMapBase::mMapLayer`, `mFogLayer`): MyGUI sorts a
  widget's children by depth again at each one added, and the map adds hundreds.
- **A save builds only the cells it holds an object of** (`WorldModel::readCellState`, once `readRecord`): half of a
  long game's were only walked through. An ESM4 cell is built for all that, as its references are known by number only
  then.
  `writeCell` builds none, and Lua's `hasBeenLoaded` is true for a cell with a state.
- **`CellStore::readReferences` answers what the save moved or disabled, and `World::applySavedChange` tells the scene
  and the distance**, in place of the cell calling the world. The move to another cell comes first: an object carried
  from outdoors into a room stood in both.
- **A save is opened and walked to its end before the running game is cleared** (`MWState::openSave`), and missing
  content files are asked about then too. A save cut short, or the answer no, leaves the game as it was.
- The global map's saved picture is unpacked on the work queue (`GlobalMap::ReadPng`), and painted as the player is
  placed on the map (`settleSaved`).
- **The content files are read outside the world** (`contentread`): `World::loadData`, `loadContentFiles` and
  `loadGroundcoverFiles` are `readContent`, which needs no world, game or window, and the world is made over the
  `LoadedContent` the engine owns. What followed the reading is `World::setUpContent`. `EsmLoader` is handed the file
  system.
- **The grass is read in the content's encoding** (`GroundcoverStore::getEncoding`): its readers had none, so a plant
  named past ASCII found no model and stood nowhere.
- **The reading starts before the window, on a thread of its own** (`Engine::startReading`, `ContentRead`), and
  `Engine::loadContent` waits for it. The archives are opened there, out of `prepareEngine`. `AsyncListener` is told its
  screen at `update`, as it reports before there is one. The windows are handed the store once it is whole, and a
  translation that asks for a game setting sooner is refused and logged.
- `Engine::load` logs how long each job took.

## A cell's references come and go

`docs/memory.md` says how. Upstream kept every cell it had loaded until the game ended.

- `CellStore` keeps its references in one part that is there or not, in place of its three states, and loads them when
  asked. `WorldModel`'s and `Scene`'s lookups lose `forceLoad`, and `hasId`, `preload` and the list of ids go: what the
  content puts in a cell is asked of `ESM::CellReferences`.
- A cell's merged list holds the deleted objects too, and who asks for the others leaves them out. It held them or not by
  who asked first, so the unload of a cell, which asks for them, could miss what Lua was moving away.
- A changed object of an ESM4 type is kept as it was while its cell is let go, as `writeReferenceCollection` leaves it
  out. What the content disables (`loadImpl`) and what `ESM4Npc` works out of it no longer count as changes.
- `PtrRegistry` remembers the cell of an object that was let go, so `WorldModel::getPtr` loads and is not const any
  more; neither is `World::write`. An emptied reference no longer takes the number of what was picked up from it.
- `World::rest` and `World::rechargeItems` go through `WorldModel`, which counts the time for the cells not loaded.
- A global script, a projectile, a moving door, who steps back from one, the console and an attack in progress keep
  their object's number and not a `Ptr`, and a sound holds the cell of its object.
  `GlobalScripts::updatePtrs` and `updateConsoleObjectPtr`, which kept those up to date, are gone.
- `LocalScripts` knows which cells run and lists no script of another. Lua's teleport listed one in any cell, which ran
  there and was listed twice once the cell loaded. An actor that walks into the next cell takes the scripts of what it
  carries along even where it has none of its own, or they ended with the cell it came from.
- `LuaManager::gameLoaded` forgets how the save numbered its content files and scripts, which would be applied to cells
  read back later. A reload of the scripts lists the objects before it runs any.

## The navigator

`docs/navigator.md` holds its decisions. `components/detournavigator` is rebuilt as `components/nav`, a library a
folder, its tests and benchmarks beside it; upstream's tests of what changed went, or expect the new behaviour. **Cost:
upstream's change to the old folder is carried over by hand**, as a conflict on a deleted file or as a new file in the
old place. Its files that hold behaviour stay off the kept-deleted list for that reason.

- **Recast and Detour are the navigator's own code** (`components/nav/polygons`, `components/nav/graph`).
- **Tiles are kept in the content store** (`Nav::TileStore`) and not in an SQLite database, which leaves the build. In
  memory they stand under the caches' byte budget. `[Navigator]` loses the settings of the database, of the cache's size
  and of the dumps to files, and `region merge area`, as the regions are cut by layers, which join without a limit.
- **The game prepares the whole world's tiles itself** (`World::prepareNavigation`), so `openmw-navmeshtool` and the
  launcher's Navigation Mesh Cache tab go. The host says where stores are kept (`EngineHost::getStoresFolder`).
- **The scene, the schedule and the mesh are the fork's**, and `Navigator` is one class that may be off, with no stub. A
  change goes through `Nav::SceneEdit`, a wait through `Loading::awaitOnScreen`.
- **A tile is built in stages over plain values** (`setGround`, `fillVoxels`, `buildPolygons`, `makeGraphTile`) and is
  one checked block in memory and on disk. Equal ground makes equal tiles; heights move by up to a voxel. A walker
  wider than a tile's border gets the paths of the widest that fits.
- **The mesh holds an object where it last rested** (`SceneEdit::settle`), and a tile that holds what moved is never
  stored. The game says at the add whether an object stands where the content placed it (`Nav::ObjectPlacement`), so
  `CellRef` marks its position or scale written.
- **A path is asked for with one value** (`Nav::PathRequest`) and goes into a vector. The settings `max nav mesh
  query nodes`, `max polygon path size` and `max smooth path size` go: less room only lost paths.
- **An actor's path is drawn by a view that reads the actors** (`MWRender::ActorsPaths`), where the AI told the renderer
  of each and a fight that ended left its line standing. `updateActorPath`, `removeActorPath` and
  `sceneutil/agentpath` go. `AiPackage::lookForPath` answers before a path is walked.
- **What the overlay shows is one value** (`RenderingManager::getNavigationView`), each kind of ground in its own colour
  (`Nav::NavigationColours`). The drawing stands in `components/nav/debugdraw`, with upstream's three files from
  `sceneutil`.
- **What stands in a cell is asked of one place**, as the preparation needs it for a cell that is not loaded:
  `Class::getCollisionType` in place of the `insertObjectPhysics` overrides, `mwphysics/objectcollision`,
  `mwphysics/actorshape` and `mwworld/navigatorcontent`.
- Its threads run at the normal priority, where upstream lowers them to idle.

Mended with it, all candidates for upstream:

- land is cut along physics' diagonals, which moves three heights the integration tests expect;
- an interior's water covers all of it, and an ESM4 cell's all of the cell; unloading takes the water out of every cell,
  and water a script raised or lowered reaches the mesh (`World::setWaterHeight`);
- the mesh asks for no more tiles than it has room for, and a change that comes while a tile is made is not lost;
- a path query no longer waits for a tile's build;
- an object's avoid area moves with it and is forgotten with it;
- a tile the mesh refuses is told as failed, and logged;
- a navigation ray goes over any number of polygons, where it ended after 16 as if something stood in its way;
- a path's end tolerance is in the game's units, where 1 meant 34 of them;
- a door an actor walks through stays out of the navigator, where it was added and never updated or removed;
- an actor is told to the navigator by its reference (`Nav::Navigator::setWalker`), where it was added at one size and
  removed at another, so a mesh stayed for ever or went while in use;
- a stuck actor keeps the way it chose to dodge (`ObstacleCheck::update`), where it always went left and forward;
- an actor held up by an open door's leaf closes it (`AiPackage::evadeObstacles`), where it looked for closed doors
  alone: the door it had opened itself kept a walker off the Council Club's stairs for minutes;
- a door is in an actor's way by its leaf (`getDoorInTheWay`), where it was looked for by its hinge, within 60° of the
  actor's front, which a closed door right before it can be outside of;
- an actor that something moved off its path asks for another (`AiPackage::pathTo`), where it walked on by the old one:
  a door it stepped back from left it behind a fence in Addamasartus.

## Runs that repeat

Two runs of one seed must draw the same frames (`./omw repeat`), and each of these broke it:

- the wind on a paused frame, held as upstream holds the thunder;
- `osgParticle::BoxPlacer`, whose `rand` NVIDIA's driver also draws from: `NifOsg::BoxPlacer` draws from `Common::Rng`;
- `CopyRigVisitor`, which added a skinned part's pieces by address (a candidate for upstream);
- the optimizer, which merged only what shared one state object, not what held the same (`LessStateContent`);
- `Scene::CellStoreCollection`, now a `std::vector` in load order (a candidate for upstream);
- the scripts' `math.random`, seeded with the world (`LuaState::seedRandom`).

## What a crash report says

- `components/crashcatcher` is a Crashpad monitor process, with a keeper that holds an AppImage's mount for it
  (`Crash::keepImageMounted`).
- A log line is written whole, in one write with its stamp, as the monitor appends to the log from another process. The
  stream's buffer is ours: Boost.Iostreams' cut a long message into pieces, each short of its first character.
- A crash note (`Crash::NoteScope`) says what a model's load, a save's load and a cell change were doing.
- The fatal error box reads `OPENMW_CRASH_DIALOG` and shows after the error is logged: under a harness it waited for a
  click with nothing in the log.
- `Startup::setupLogging` takes the configured user data folder, for every program's reports and not the game's alone.
- `OPENMW_RECAST_MAX_LOG_LEVEL` goes: `OPENMW_DEBUG_LEVEL` shows the navigator's log too.
- `crash hang seconds` sets the hang watch's limit, for a machine whose loads outlast it.

## What the harness holds of the game

- `Engine::frame` calls its host once more as the frame ends (`EngineHost::afterFrame`), behind the wait for the scripts:
  the harness walks the world's tables there, which a script beside the draw may add to.
- `OMW::EngineHost` holds a sky between two weathers, a stated hour, a script's message boxes and the folders of the
  run's own.
- `DateTimeManager::setGameTime` places the clock either way, and the date goes back with it (`setDay`), where
  upstream's moves on alone: a stop that ran past midnight is followed by one that stands a day before.
- The tests: death tests in the `threadsafe` style for ThreadSanitizer, a run's folder keyed on the process, and each
  test's folder emptied at its start.

## The interface

- **The settings window and the launcher offer only what the ray tracer honours** (`RtxSupportTest`), with `[RTX]` pages
  and an HDR box of their own. The rasterizer's keys stay in `settings-default.cfg`, which it reads.
- **The fork's name**, OpenMW RTX, in the launcher's and the wizard's titles and the menu entry.
- **The port to SDL3**, for the pixel density and scale of a fractionally scaled Wayland desktop:
  - `[Video] gamma` is the renderers' own, as SDL3 has no gamma ramp, and `[Video] contrast` goes;
  - a controller's buttons are bound by place and named by the label on the pad;
  - the mouse's relative motion is SDL's own, and the pointer goes unwrapped where Wayland refuses warps;
  - a window waits to leave fullscreen before its mode changes, and holds a display mode in exclusive fullscreen alone,
    which shows the desktop's pixels at any scale (`pickDesktopMode`);
  - `[Video] window width/height` hold the desktop's unit, rounded, and only a restored window's size is stored, where
    one in pixels shrank at every start;
  - a hidden, minimized or occluded window draws nothing and pauses, as KWin reports a minimized one occluded (KDE bug
    492924);
  - a Lua cursor is sized in the frame's pixels.
- **The scale and the font size apply while the game runs** (`docs/interface.md`): every text and list is the fork's
  (`Gui::TrackedText`, `Gui::ListBox`) in MyGUI's factories, `Gui::InterfaceFonts` owns the fonts, and `FontWrapper`
  goes.
- A no-break space is drawn as a space in the game's bitmap fonts: the Russian font holds a letter in its slot, so a
  percentage read "120á".
- **The launcher's look** (`docs/look.md`): `QtUtil::Application` dresses it and the wizard, with icons drawn from
  Lucide in place of Oxygen's. Upstream's Windows dark mode goes, with its style sheets. The launcher's window has no
  minimum of its own, and the content selector's game list takes a third of its row.
- **The launcher downloads DLSS** into `getUserLocalDataPath`: NVIDIA's library is the player's to install.
- **A Light bolt that strikes no actor lights the surface it struck**, as the user asked: built-in scripts
  (`files/data-mw/scripts/omw/surfacelight/`), no engine code.

## Faults fixed

Those upstream has an issue for:

- An empty fallback value ended the game at its start (#9213), as a Morrowind.ini with its movies blanked imports.
- A stick let go in a menu kept turning the camera once the menu closed (#8863).
- Alchemy's filter forgot its selection after each potion (#8143). Upstream's own fix stands beside ours.
- The launcher dropped from the load order every file no data folder held (#7300).
- **A murder no one saw was charged, and a killing blow was an assault besides** (#8818), where Morrowind.exe charges
  neither ([UESP](https://en.uesp.net/wiki/Morrowind:Crime)): `commitCrime` wants a witness who sees it, and
  `Npc::onHit` has the victim react after the blow. Upstream's fix stands beside it, though its `lethalHit` never
  arrives true.
- A digit typed on the keypad also moved the slider under the pointer (#8552).
- **Far from the world's origin a body walked on a float's grid, and at a speed rounded to it** (#4175,
  `.notes/research/2026-12-05-a-far-land-on-a-float-grid.md`), and so did an object a script moved. A place is a double
  from the physics to the scene node, in a type of its own (`Measures::WorldPosition`), as an `osg::Vec3d` becomes a
  `Vec3f` with no line saying so. `RefData` owns it, and `ESM::Position` is narrowed from it in one setter. It holds
  glm's vector, which upstream is moving to as well (!5795, !5959), so 23 of upstream's files convert where they meet it
  through `Convert`, until their own vectors are glm's. Cost: a merged call of `moveObject` takes the wrapping,
  `Measures::WorldPosition(Convert::toGlm(pos.asVec3()))`, and `SceneUtil::writeScene` writes positions as doubles.

The world:

- A pathgrid's edge to a point that is not there is left out at load, as the game read past its points.
- **A script's reference lookup walked every reference of every loaded cell**, frames of up to 1.9 s on the handheld
  (`.notes/research/2026-11-17-longest-frames.md`). A loaded `CellStore` keeps its ids' hashes sorted and asks them
  first.
- A reference whose number names a master its plugin does not list is left out at load (`adjustRefNum`), as it was taken
  for the plugin's own.
- Standing a reference on the ground, or a strike on the water, rounded its place to floats.
- An actor that walked between two cells stopped ringing the water once the first unloaded (`MWRender::WaterWakes`).
- `GetMasserPhase` and `GetSecundaPhase` read a new moon until the sky dome existed.
- The void reset measured against a point every interior lowered and no moved object changed (`MWWorld::LowestPoints`),
  and `PhysicsSystem::updateScale` scales at once.
- The preloader missed what an actor the game never met may wear or hold, and the creatures a levelled list may spawn.
  `MWMechanics::appendCandidates`, split out of `getLevelledItem`, says what a list may draw,
  and `getModelsToPreload` fills `MWWorld::ModelsToPreload`, whose sheathed items the worker finds the `_sh` models of.
- The first enchanted thing to enter a cell loaded the glow's 32 sheets on the frame's thread, as no model names them.
  `RenderingManager::preloadCommonAssets` loads them with the rest.
- SDL's own driver for the Steam Deck's controls is off (`Engine::Engine`), as it waits for the controller on the
  frame's thread. The kernel's driver, or Steam's virtual pad, serves them.
- Physics says whether what a step costs was measured (`BudgetMeasurement::isMeasured`), as the guess a teleport leaves
  allows one step and is no sign of falling behind.
- A spell's preload left out the default static of an effect that names none, the area's of a bolt with no area, and all
  of an enchanted item an actor picks. `MWMechanics::getEffectStatics` says what an effect shows, to its casts and to
  `World::preloadEffects` alike. The statics the engine names itself (`MWMechanics::getEngineStatics`) and
  every effect's icon load with the common assets.
- An object a script placed got physics and no place in the navmesh.
- A sky that ended while it rained or snowed was never freed, held in a cycle by `UnderwaterSwitchCallback`.
- `getFieldOfView` returned the override's flag, 1°, wherever a field of view was overridden. The local map's view is
  built in double.
- `SceneManager` registers the serializers itself, which the game never did.

Input and interface:

- A quit is heard while the game loads (`InputWrapper::capture`): SDL's quit stayed queued behind the loading screen, so
  neither a closed window nor a signal ended a start that prepares content for minutes.
- A key's `symbol` in Lua was a stray byte past ASCII, and nothing past Latin-1.
- The mouse's motion over a loading screen, a movie or a blocking message box came out as one frame's.
- `openmw_settings_window.layout` named `ScriptBox` twice, which an XML parser refuses, and `openmw_mainmenu.layout` cut
  the version text at a larger font.
- The launcher wrote its shown language's encoding over `openmw.cfg`'s at every Play.

Files and parsing:

- The settings file and a save were written in place, so a crash or a full disk left part of either: both go through
  `Platform::writeWhole`.
- The wizard wrote wherever an archive named, a `..` or a root among them: `Files::pathInside` refuses what leads out.
- `BSAFile::addFile` ruined the archive, or never returned, on a failed stream, an offset past 4 GiB or an empty entry.
- OSG's COLLADA reader ran past the model into the heap, as it parses its stream as a C string. A COLLADA rig is copied
  with its state set shared, where a deep copy read past an image's buffer on Windows.
- `Common::toNumeric` refuses `inf` and `nan`, and `1.5x` and `0x10`, which Clang's stream took.
- A post-processing integer is held to `int`'s range before its conversion, as Clang folded the later check away.
- `extern/Base64`, which read past its table, and `extern/smhasher` are `Settings::decodeBase64` and
  `Common::murmurHash3`.
- The path of the executable was taken from a failed `read_symlink`.
- The log's listener was replaced with no lock while other threads logged through it.
- An event type logged in hex left every later number in hex.

## One standard for the tree

Upstream's code is held as the fork's. `omw upstream-merge` lays out and rewrites upstream's side first, so a
conflict stays where the edits overlap.

- **One set of warnings on every compiler** (`cmake/Checks.cmake`), with the edits that keep upstream's code clean,
  `extern/sol3` included.
- **The layout** of every C++ and CMake file, LF line ends, includes in `AGENTS.md`'s five blocks, `<cstdint>`'s fixed
  widths and `#pragma once`, all written by `omw format`. Cost: a header upstream adds with a guard of another shape is
  named by `omw lint pragmas`.
- **`.clang-tidy` over upstream's code too**, its naming kept. Past the mechanical: enums given a zero
  (`ESM::AI_None`), flag enums typed `std::uint32_t`, `std::ranges` in place of one-use comparators,
  `Platform::userHome` for `getpwuid`, `QtUtil::ScalableIcon`'s copy registered as the original is, and
  `openmw-iniimporter` without its own `wmain`. Cost: upstream code a merge brings that the checks refuse.
- **Every conditional the pinned set and the compiler floors decide is unwrapped**: older FFmpeg, Bullet, Qt and MSVC,
  32-bit Windows, GCC's workarounds, and the rasterizer's multiview, GLES and OSG 3.6.5 branches.
- **What is general stands in `components/common`** and no longer in `components/misc`, its types spelled bare and its
  functions with `Common::`. `driver/renames.py` names every file and name that moved, and the merge reads upstream
  through it. It names no library: `rotateVec2f` and `getVectorToLine` lose their OSG overloads, their seven callers
  converting, and `format` refuses whatever is no scalar in place of MyGUI's string by name. Cost: a comment of
  upstream's keeps the old name.
- **What else was in `components/misc` is with its subject**, by the same table, and the folder is gone: its helpers of
  one subsystem or one owner went to each, and `threads`, `measures` and `framing` are new. What Qt needs of the
  components is `components/qtutil`, out of `files`, `vfs`, `l10n` and `misc`, as a folder is one library's. Gone, as
  nothing used them: `strongtypedef`, `typetraits` and `progressreporter`; and `utf8qtextstream`, which asked of
  `QTextStream` what is its default in Qt 6.
- **The log, the files and the virtual file system stand below the content loader**, a library each. So what a program
  starts with left `debug` for `components/startup`, the OpenGL debugging and drawing for `sceneutil`, and the archives
  `vfs` for `bsa`.
- **No system branch outside `components/platform`**: `Files::LinuxPath` and `Files::WindowsPath` are one
  `Files::TargetPath`, and `WinMain` stands in `mainwin32.cpp`.
- Macros became functions or templates, and the vendored OpenAL Soft and GL headers the set's.
- Each `long` was chosen by hand, so the Lua `seek` offset is 64 bits on Windows too; unshield's file numbers are
  signed, as 1.7.0 states them. The launcher's skip-menu box is connected by member, where Qt matched a name that did
  not exist.
- `<cassert>` and `<set>` are included where MyGUI 3.5 no longer brings them, as upstream's !5962 does.

## The build

`docs/build.md`. Cost: a conflict with every upstream change to a CMake list, an option, a found package or the install,
which the merge places in this layout.

- **CMake 4.4 and `CMakePresets.json`**, the top-level list split by responsibility under `cmake/`, every setting on a
  target and every option named `OPENMW_*`.
- **Every library from the static vcpkg set or a pinned archive**, in place of the system's and upstream's prebuilt one.
  The finders it replaces go, and OSG's plugins are registered in one generated file (`osgplugins.cpp.in`).
- **One build in place of upstream's switches**: gone are every `OPENMW_BUILD_*`, plain Lua, the system's TinyXML,
  coverage, precompiled headers, the unity build, multi-config generators, CPack, NSIS and the system-install layout.
- **Sources by name in `target_sources`**, in place of the stem macros and `file(GLOB)`. `openmw-lib` is an object
  library, and `openmw-components` links privately what none of its headers includes.
- **AlmaLinux 8 for CI's Linux builds, the set and the release**; Ubuntu for a desk and the tsan job.
- `components-tests` links SDL ahead of Qt: each defines Wayland's colour management tables, and with Qt's older one SDL
  crashed at its start.
- **The version comes from Git, so a build needs a clone.** It names itself `OpenMW-RTX <release>` over upstream's
  version and commit, and the help links name upstream's `latest` documentation.
- `extern/`'s projects are the tree's own targets, their warnings off. The test binaries share an object library
  (`components/testing`), and CTest runs each benchmark's dry run.
- `omw translations [--purge]` in place of the two targets.
- **The install is one portable folder** of what the programs read at run time, without the AppStream metadata
  (`files/openmw.appdata.xml`, kept deleted).

## Out of the tree

- **OpenMW-CS and the console tools** (`bsatool`, `esmtool`, `niftest`, `openmw-bulletobjecttool`,
  `openmw-essimporter`), with their tests, `extern/osgQt` and what only they read in `components/`: the editor held a
  third of the merges that conflicted, and upstream's own programs edit and unpack the same content.
  `Settings::Manager::load` takes no switch for the editor's settings, and `components/version` states no copyright
  year, which only the editor's About showed. Cost: no import of the original game's saves.
- **GitLab's pipeline, macOS and Android**, with every branch of theirs, the FreeBSD, OpenBSD and MinGW ones, and the
  from-source builds of OSG, Bullet and ICU. `omw integration` pins the example suite's revision, which `upstream.yml`
  copies from upstream's pipeline.
- `docker/`, upstream's Ubuntu build, which cannot build through `omw`.
- Upstream's project files with no use here: `docs/` and `manual/`, whose place the fork's own documents take,
  `CONTRIBUTING.md`, `CODESTYLE.md`, `.readthedocs.yaml`, `.resubmitted_merge_requests.txt`, the Teal declarations,
  `osg_stats.py`, `HOWTO-benchmark.md` and the size scripts GitLab ran.
- `components/stereo/multiview.cpp`'s `sMultiview`, written and never read, which Clang's warning stopped the build on.

## The fork's own files

`README.md`; `env/`, upstream's `CI/` renamed for what it holds; the workflows; the root tooling; and `AUTHORS.md`, in
Markdown with the fork's section first and no name dropped, where a merge adds an upstream name to its list.
