# Proposal: the navigator's tiles prepared on the loading screen

**Waits for `proposal-navigator-overhaul.md`**, which changes what a stored tile is and takes over this plan's thread
priority and moves. Its names replace the ones below.

On a first visit the game builds the navigation tiles around the player while the player waits: over an empty store, 18
of a vanilla tour's 93 legs stopped on "Building Navigation Mesh", the longest for 2.5 s. The tool meant to prevent
this, `openmw-navmeshtool`, does not. The figures are in `docs/research/2026-12-30-baking-the-navigators-tiles.md`.

## What is wrong

- **What stands in a cell's mesh is written down twice**, once in the scene and once in the tool, and the two differ.
  The tool files water indoors at the wrong position, so no flooded interior matches what the game asks for. It leaves
  out fixed lights and open sea.
- **The tool gathers a different neighbourhood than the game.** The game builds a tile from the nine cells it has
  loaded. The tool builds it from the whole world, so an object reaching in from a tenth cell makes another tile.
- **The bake is a second route.** Content is prepared on the loading screen; tiles need a button on a launcher tab.
- **A waiting frame stands on a thread that runs last.** The navigator's worker lowers itself to the system's idle
  class, so where other programs hold the cores it hardly runs. Over a full store such waits took 2.6 and 6.5 s.

## What changes

```
start:   load data ─ compile kernels ─ prepare content ─ prepare navigation ─ menu
                                                         │
                           skipped where the files stand as they did
```

- **The game bakes on the loading screen**, after the content, under "Preparing Navigation". A quit stops it, and the
  next start goes on from the tiles already stored.
- **It bakes the whole world, place by place, as the game loads it.** A place is one interior, or one outdoor cell. For
  an outdoor place it loads that cell and its eight neighbours, as the game does around a player, and builds the tiles
  whose centre lies in the middle one. Same cells, same rule, same tiles.
- **An interior is baked for the sizes it holds**: a person's, and those of the creatures placed there or spawned by its
  lists. Outdoors everyone paths at one size.
- **One rule says what stands in a cell**, and the scene and the bake both call it.
- **What the bake lacks, play builds and stores, as today**: tiles a script changed, a creature a script brought
  in, and tiles at the loaded grid's edge, which hold only what the loaded cells do.
- **The navigator's thread runs at ordinary priority.** A stored tile still goes through it into the mesh.
- **The tool, its launcher tab and its protocol go.**

| first start | today's preparation | the bake adds | on disk |
|---|---|---|---|
| vanilla | about 5 s | 69 to 89 s | 656 MiB |
| vanilla, a handheld | not measured | 398 s | |
| Fullrest Repack | about 320 s | 270 s | 2.2 GiB |

The first and last rows are from a high-end laptop with other work running. All three are gathered as the tool
gathers; loading nine cells a place adds an estimated 2%, and the creatures' sizes an estimated 15% on vanilla. A
later start with changed content rechecks in 4.0 s on vanilla, 7.2 s on the handheld and 19.6 s on the Repack.

## Final form

What stands in the mesh, in `apps/openmw/mwworld/navigatorcontent.hpp`:

```cpp
/// The ground and water a cell puts into the navigation mesh.
struct NavigatorGround {
    osg::Vec2i mCell;                                           // (0, 0) indoors
    std::int32_t mCellSize;                                     // the int32 maximum indoors
    std::optional<DetourNavigator::HeightfieldShape> mHeights;  // none indoors; views `land`
    std::optional<float> mWaterLevel;
};
NavigatorGround makeNavigatorGround(const Cell& cell, float waterLevel, const ESM::LandData* land);

/// The model `ptr` is drawn and collides with, empty for a hidden marker.
VFS::Path::Normalized getSceneModel(const ConstPtr& ptr);

/// Whether an object of `shape` stands in the mesh: one that collides with more than sight, and any swinging door.
bool standsInNavMesh(const ConstPtr& ptr, const Resource::BulletShape& shape);

/// The size everyone paths at outdoors, and a person indoors.
DetourNavigator::AgentBounds getDefaultAgentBounds();

/// Each size an actor of `interior` paths at, once: the default, those placed there, and all its lists can spawn at
/// any level. Leaves out what the navigator does not support.
std::vector<DetourNavigator::AgentBounds> collectAgentBounds(const CellStore& interior, const ESMStore& store,
    const DetourNavigator::Settings& settings, Resource::BulletShapeManager& shapes, const VFS::Manager& vfs);
```

Below it, each called by the scene's path and by the bake:

```cpp
// mwworld/class.hpp: in place of the insertObjectPhysics overrides; none for what does not collide
virtual std::optional<MWPhysics::CollisionType> getCollisionType(const ConstPtr& ptr) const;

// mwphysics/objectshape.hpp: the first half of PhysicsSystem::addObject
std::shared_ptr<Resource::BulletShapeInstance> loadObjectShape(
    const MWWorld::ConstPtr& ptr, VFS::Path::NormalizedView model,
    Resource::BulletShapeManager& shapes, const VFS::Manager& vfs);

// mwphysics/actorshape.hpp: the first half of PhysicsSystem::addActor, and the size Actor works out
std::shared_ptr<const Resource::BulletShape> loadActorShape(
    const MWWorld::ConstPtr& ptr, VFS::Path::NormalizedView model,
    Resource::BulletShapeManager& shapes, const VFS::Manager& vfs);
osg::Vec3f getActorHalfExtents(const MWWorld::ConstPtr& ptr, const Resource::BulletShape& shape);  // scaled
```

One tile, in place of `generatenavmeshtile.*`:

```cpp
// detournavigator/baketile.hpp
enum class TileBake { Stood, Built, NoGround, Failed };
TileBake bakeTile(const Settings& settings, const AgentBounds& agent, ESM::RefId worldspace,
    const TilePosition& tile, const RecastMesh& mesh, NavMeshTileStore& store);
```

The places and the run, in `apps/openmw/mwworld/`:

```cpp
// navmeshplaces.hpp
struct InteriorPlace { const ESM::Cell* mCell; };                       // every tile of it, at each size it holds
struct ExteriorPlace { osg::Vec2i mCell; };                             // the tiles centred in it, of nine cells
using NavMeshPlace = std::variant<InteriorPlace, ExteriorPlace>;

/// Every interior, and every outdoor cell with a record or land and each cell beside one: the open sea off a shore.
/// ESM4's cells are left out.
std::vector<NavMeshPlace> collectNavMeshPlaces(const ESMStore& store);

// navmeshpreparation.hpp
class NavMeshPreparation {
public:
    struct Setup {
        const ESMStore& mStore;
        ESM::ReadersCache& mReaders;                                    // under mReading: it has no lock
        Resource::ResourceSystem& mResources;
        const DetourNavigator::Settings& mSettings;
        DetourNavigator::NavMeshTileStore& mTiles;                      // outlives this
        std::size_t mHands;                                             // every usable CPU but one
    };
    explicit NavMeshPreparation(const Setup& setup);
    ~NavMeshPreparation();                                              // stops each hand after its tile
    Misc::JobProgress await(std::chrono::milliseconds patience);        // places done, of all
    void finish();                                                      // notes the content as prepared

private:
    const Setup mSetup;
    const std::vector<NavMeshPlace> mPlaces;
    Resource::BulletShapeManager mShapes;                               // held to the game's cache budget
    std::mutex mReading;
    std::atomic<std::size_t> mNext = 0;
    std::vector<std::jthread> mThreads;                                 // last: joined first
};
```

Changed:

```cpp
// detournavigator/navmeshtilestore.hpp: a second kind of entry, with no payload
bool isPrepared(const ContentStore::Key& content);
void notePrepared(const ContentStore::Key& content);

// detournavigator/navigator.hpp: the store is lent; null where the disk cache is off
std::unique_ptr<Navigator> makeNavigator(const Settings&, NavMeshTileStore*, Resource::CacheBudget&);

// detournavigator/asyncnavmeshupdater.cpp: process() no longer calls Misc::setCurrentThreadIdlePriority

// mwworld/worldimp.hpp: Engine calls it after prepareContent
void prepareNavigation(Debug::Level maxRecastLogLevel, Loading::Listener& listener);
```

```
World ── owns ── NavMeshTileStore                 declared before the navigator, so it goes after it
  ├─ prepareNavigation
  │    nothing where the navigator or its disk cache is off, a quit was asked, or isPrepared(content)
  │    └─ NavMeshPreparation                      lives for the call, under awaitOnScreen
  │         each hand: take a place
  │                    ├─ load its cells          CellStore of its own, under mReading
  │                    ├─ sizes                   collectAgentBounds indoors, else the default
  │                    ├─ ground, shapes          a TileCachedRecastMeshManager of its own
  │                    └─ bakeTile, each tile at each size ─► NavMeshTileStore
  └─ init ── Navigator                            borrows the store
```

`JobProgress` moves to `components/misc` and `awaitOnScreen` to `components/loadinglistener`, since neither is the
renderer's. Deleted: `apps/navmeshtool`, `components/navmeshtool`, `generatenavmeshtile.*`, the launcher tab with its
process handling, and their CMake and install lines.

## Decisions

- **The whole world is baked** *(user)*. Refused: interiors and the ground around arrivals alone, a quarter to a third
  of the time, which leaves the open country to be built as it is crossed.
- **Creatures' sizes are baked where the creatures are** *(user)*. Entering a room waits for every size in it, and 27 of
  74 interiors visited held one that is not a person's. Refused: every size in every room, 21 more of them on vanilla,
  nearly all for tiles never asked. Refused: a person's size alone, which leaves those rooms waiting.
- **A place is loaded as the game loads it.** The tiles centred in a cell lie well inside its nine, so none is cut off
  at an edge. Refused: the whole exterior in one mesh, as the tool has it, which makes other tiles near a cell's edge
  and holds every shape of the world at once, 3.6 GiB at the Repack's peak.
- **A hand does a place from end to end.** What is held is at most a place a hand. Refused: one thread that gathers for
  the rest, which needs a queue and a bound for it, and was still gathering when the measured bakes ended.
- **Cells are read through the game's `CellStore`**, so moved and deleted references follow the game's reading. An ESM4
  cell is left to play: loading one registers its objects with the world.
- **The shapes are held to the game's cache budget**, which a thread of its own keeps on the loading screen too. The
  physics makes its own shape manager later, in `World::init`.
- **"Prepared" is an entry in the tile store**, keyed by the tile's version, the settings, the default size, and the
  stamps of the content files and of every model that a colliding record or an actor names. The colliding ones are
  4,318 on vanilla and 30,397 on the Repack. It is written after the tiles, on the store's one thread, and goes when
  they go. Refused: a manifest beside them, a second format to read, age and bound. A wrong stamp costs a miss, never
  a wrong tile, because tiles are found by content.
- **After a content change every place is gathered again** and only missing tiles are built: 4.0 s on vanilla. Refused:
  a record a place, since one new plugin can change any record and so any place.
- **The tool, its launcher tab and its protocol go** *(user)*, as the content store refused a launcher tab for a second
  route. Upstream made 20 commits to the tool in the past year, which the kept-deleted list absorbs, and 12 to the
  launcher page, which conflict by hand. Refused: hiding the tab alone, which leaves the page starting a program that is
  gone.
- **The navigator's thread is not lowered** *(user)*. With every core busy and every tile stored, no frame waited for a
  tile; on a handheld a flight's median frame grew by 0.6 to 0.9 ms, as more tiles are built while it flies. Refused:
  below normal, which cost the handheld the same and fell behind where tiles were missing. Refused: raising the thread
  while a frame waits, which Linux does not let a thread in the idle class do.
- **The game goes on asking for tiles at the loaded grid's edge.** They are built in the background and nothing waits
  for them. Refused: asking only for tiles whose cells are all loaded, which cuts the mesh at about 6,190 units where
  actors move out to 7,168, and changes a test of upstream's.
- **World code owns the preparation, not the renderer**: the tiles are the game's, whichever renderer runs.

## Plan

Each batch leaves the build and the tests green.

1. **The thread's priority**, which stands alone and helps before the rest lands. The change goes into
   `.notes/UPSTREAM.md`.
2. **Moves alone**: `JobProgress`, `awaitOnScreen`.
3. **The one rule**: `getCollisionType`, `loadObjectShape`, `loadActorShape`, `getActorHalfExtents`, `getSceneModel`,
   `navigatorcontent`, with the scene and the physics calling them. No tile's key changes: a vanilla tour over a store
   it has filled builds no more tiles after than before.
4. **The preparation**: the store lent by `World`, `bakeTile`, `NavMeshPreparation`, the engine's call.
   - A cell set gathered by the scene and by a hand gives the same keys: flooded, dry, without land, with a fixed light,
     a carried light, a swinging door, an avoid shape, a moved and a deleted reference.
   - An interior gives its sizes: none but the default, a placed creature, a scaled one, a list, a list in a list, one
     that names itself, one the navigator does not support.
   - A second start builds nothing; a stopped one resumes; a changed model builds only its tiles.
   - The exterior places' tiles cover the land once: no tile belongs to two cells, and none between two is left out.
5. **The removal**: the tool, the tab, the protocol, `generatenavmeshtile.*`. The tool's test moves to `bakeTile`; the
   paths go on `.github/kept-deleted.txt` and the change into `.notes/UPSTREAM.md`.
6. **Proof**: a tour over a fresh preparation builds no tile indoors, and outdoors only tiles that touch a cell not
   loaded, or that an object in one reaches into. With every core busy no leg stops for a tile. The
   preparation is timed on the laptop, the handheld and Windows, with its peak memory on the Repack.

When it lands, `docs/navigator.md` takes the decisions. "The running game goes on writing the navigator's tiles" stays,
its refusal narrowed to a bake of every size.
