# Proposal: the navigator rebuilt, and its tiles prepared on the loading screen

The navigator finds good paths, is hard to change, and builds its tiles while the player waits. Over an empty store, 18
of a vanilla tour's 93 legs stopped on "Building Navigation Mesh", the longest for 2.5 s. This rebuilds it as stages
over plain data, then prepares every tile on the loading screen of the first start.

The figures are in `docs/research/2026-12-30-one-navmesh-or-several.md` and
`docs/research/2026-12-30-baking-the-navigators-tiles.md`. *(user)* marks a decision the user made.

## What is wrong

**In the navigator:**

- **What is known of a tile has no one home.** It is spread over about fourteen containers under eight locks, and half
  of `docs/navigator.md` is rules that keep them in step. One copy is known to go stale: a tile's gathered triangles are
  kept with a version of their own, and a change that comes while they are gathered is lost.
- **A size starts too early.** Gathering triangles and filling voxels take over 40% of a build indoors and are the same
  for every size, but each size's build does them again.
- **A build cannot be tested alone.** Width, headroom, step height, slope and the seam between two tiles are held by no
  test.
- **A write says whether it holds the lock by a pointer** that is null when it does not, in 48 lines of headers.
- **The stored tile is Recast's memory written out**, a file each: 656 MiB on vanilla for what packs into 111.
- **It is no library.** Settings include its types and it includes settings, and `misc/guarded.hpp` pulls Detour into
  files that log a string.

**Around it:**

- **What stands in a cell's mesh is written down twice**, in the scene and in `openmw-navmeshtool`, and the two differ.
  The tool files water indoors at the wrong position, so no flooded interior matches what the game asks for. It leaves
  out fixed lights and open sea.
- **The tool gathers another neighbourhood than the game.** The game builds a tile from the nine cells it has loaded,
  the tool from the whole world, so an object reaching in from a tenth cell makes another tile.
- **The bake is a second route.** Content is prepared on the loading screen; tiles need a button on a launcher tab.
- **A waiting frame stands on a thread that runs last.** The navigator's worker lowers itself to the system's idle
  class. On a busy machine, waits over a full store took 2.6 and 6.5 s.

What is good stays: Recast and Detour, the store found by content, the memory budget, objects held where they rest, and
the order in which a wait is served.

## What changes

```
main thread     Scene ── objects at rest, land, water, links
                  │ gather
worker          TileGeometry ── triangles, water, links of one tile
                  │ fillVoxels                              only where a size misses the store
                VoxelField ── solid ground, no water
                  │ buildPolygons, for each size            water, headroom, width
                TileMesh ── one block, the same in memory and on disk
                  │ makeTileBytes                           doors and pathgrid links
                NavMesh ── one a size, locked only to swap the tile in

start:   load data ─ compile kernels ─ prepare content ─ prepare navigation ─ menu
                                                         │
                           skipped where the files stand as they did
```

- **Each step is a function of what it is handed**, with no thread, lock or clock.
- **Each fact of a tile has one owner.** The scene knows what stands in it, a mesh whether it holds it, and the
  schedule what work is on it. Nothing is kept of the gathered triangles once a job ends, so nothing can go stale.
- **A job is a tile, with the sizes that want it.** The sizes share one gathering and one voxel field.
- **The game bakes on the loading screen**, after the content, under "Preparing Navigation". A quit stops it, and the
  next start goes on from the places already stored.
- **It bakes the whole world, place by place, as the game loads it.** A place is one interior, or one outdoor cell. For
  an outdoor place it loads that cell and its eight neighbours, and builds the tiles centred in the middle one.
- **An interior is baked for the sizes it holds**: a person's, and those of the creatures placed there or spawned by its
  lists. Outdoors everyone paths at one size.
- **One rule says what stands in a cell**, and the scene and the bake both call it.
- **What the bake lacks, play builds and stores, as today**: tiles a script changed, a creature a script brought in, and
  tiles at the loaded grid's edge, which hold only what the loaded cells do.
- **The bake tool, its launcher tab and its protocol go.**

| first start | today's preparation | the bake adds | on disk, today's tiles | on disk, packed |
|---|---|---|---|---|
| vanilla | about 5 s | 69 to 89 s | 656 MiB | 111 MiB |
| vanilla, a handheld | not measured | 398 s | | |
| Fullrest Repack | about 320 s | 270 s | 2.2 GiB | about 0.4 GiB, by vanilla's ratio |

The times are of today's build, from a high-end laptop with other work running where no machine is named. Loading nine
cells a place adds an estimated 2%, and the creatures' sizes an estimated 15% on vanilla before the sizes share their
voxels. A later start with changed content took 4.0 s on vanilla, 7.2 s on the handheld and 19.6 s on the Repack.

## One mesh for every size

**It is tried first, for speed, before anything is rebuilt** *(user)*. It is possible and exact, and was slow in a trial
nobody had made fast. The mesh is the bare floor. Each polygon keeps how wide a body passes between each two of its
openings, and each cell of floor its distance to the nearest wall. A search asks for its walker's width. Held against
the voxels over 150 vanilla interiors:

| | a mesh a size | one bare mesh |
|---|---|---|
| right answers, of 27,000 | 26,972 | 27,000 |
| paths nearer a wall than the body, by over a voxel | about a third | none |
| a person's search, mean | 6 µs | 73 to 143 µs |
| the worst search | 0.4 ms | 6.2 ms |
| polygons | 756,000 for three sizes | 754,000 for any width |
| polygons where people alone walk | 244,000 | 754,000 |
| kept beside the mesh | | widths and wall distances, for each height |
| a size nobody has met yet | is built, and may be waited for | is answered, once its height is there |
| search, lines, rays, random points | Detour's | ours |

### The round

One round, in throwaway code, on the same 150 interiors and 27,000 questions. **It wins if all of these hold**, each
timed against a mesh a size in the same run, line included on both sides:

- **the mean, for each of the three sizes, is at most twice Detour's**;
- **the worst search is at most twice Detour's**;
- **all 27,000 answers stay right, and no path comes nearer a wall than the body by over a voxel.**

Then, before it is taken, what was never tried is held to the same limits: the land outdoors, water, rays and random
points. A walker's swimming depth depends on its height, so water is where the shape may still fail.

**The round also says whether a tile can hold every height.** The widths differ by the walker's height, and the trial
made them for one height a run. Of three heights, 46% of polygons need one row, 34% two and 20% three.

Where the time goes tells where to begin. A person's search settles 474 openings, and 19 µs of it are floods over the
cells of the first and last polygon. The line reads the wall distances of every cell it crosses.

**If it misses a limit, the navigator keeps a mesh a size**, and nothing else here changes. The round's numbers go to
`docs/research/` either way.

### What the answer changes

The form below is written for a mesh a size. What the table does not name is the same for both. Its right column is for
a tile that holds every height; if none can, a height stands where a size does now.

| | a mesh a size | one bare mesh |
|---|---|---|
| `buildPolygons` | takes `AgentVoxels` | takes no walker, and adds the widths and wall distances |
| `TileMesh` | polygons and detail | the same, with a row of widths and distances for each height that needs one |
| a tile's key | ground and walker | ground alone |
| `TileJob`, `post`, `finish` | a `SizeMask` | the tile alone |
| `Area` | up to 32 `Walker`s | one `NavMesh` |
| `addAgent`, `removeAgent`, `collectAgentSizes` | as below | gone |
| `findPath` and the other queries | Detour's search | ours, behind the same signatures |

A patent, US 8,810,566, covers one mesh for many sizes by lines set off from its walls, or arcs round its corners, at
the walker's radius. The trial uses neither, and the round keeps it so. Whether that is enough is a lawyer's question,
to be answered before a release carries the mesh.

## Final form

### Folders

`components/nav`, namespace `Nav`, a library a folder by the renderer's rules (`openmw_rtx_library`):

```
types        what settings, AI and Lua name; below openmw-components
  ↑
tile         one tile, from values to bytes: Recast, Detour's tile builder
  ↑    ↑    ↑
scene store mesh       Bullet │ disk and RAM │ Detour's queries
  ↑    ↑    ↑
navigator              the navigator, its schedule, its threads, and the bake of a place
debugdraw              flat vertex lists, over tile and mesh
```

| library | may not include |
|---|---|
| `types` | anything but the vector types |
| `tile` | Bullet, ESM, the store, threads |
| `scene` | Recast, the store, `Resource` |
| `store` | `scene`, `mesh` |
| `mesh` | `scene`, `store`, Bullet |
| `navigator` | the settings' values, the loading listener, ESM but for `RefId` |

About 9,700 lines come to an estimated 6,700. `mwworld/navigatorsettings` reads the settings, and `mwrender` turns the
debug lists into nodes. `JobProgress` moves to `components/misc` and `awaitOnScreen` to `components/loadinglistener`,
since neither is the renderer's.

### The stages

`BuildSettings` is today's `RecastSettings` without its log level, `TileRange` today's `TilesPositionsRange`, and
`TimePoint` the steady clock's. A type not declared here keeps its present form.

```cpp
// types/agentbounds.hpp: as today, with CollisionShapeType. types/link.hpp: a door's or a pathgrid's
struct Link { osg::Vec3f mStart, mEnd; AreaType mArea; };

// tile/agentvoxels.hpp: all that a tile's polygons depend on in a walker
struct AgentVoxels {
    std::int32_t mRadius;                       // at most the border less 3: a wider walker paths at the widest
    std::int32_t mHeight;
    std::int32_t mSwimDepth;
    auto operator<=>(const AgentVoxels&) const = default;
};
std::optional<AgentVoxels> toVoxels(const AgentBounds&, const BuildSettings&);  // none for one too low or too thin

// tile/tilegeometry.hpp: tile-local, so equal ground makes equal tiles wherever it lies
struct WaterPlane { osg::Vec2f mMin, mMax; float mLevel; };
struct TileGeometry {
    std::vector<float> mVertices;               // the land's among them
    std::vector<std::int32_t> mIndices;
    std::vector<AreaType> mAreas;
    std::vector<WaterPlane> mWater;
    std::vector<Link> mLinks;                   // no part of the key: the polygons do not depend on them
    bool mHoldsMoved;                           // then never stored
};

// tile/voxelfield.hpp
class VoxelField;                               // Recast's solid field, unfiltered: each filter needs a height or water
Result<VoxelField, BuildError> fillVoxels(const TileGeometry&, const BuildSettings&);

// tile/tilemesh.hpp: one block, header and trimmed arrays; what the store writes and Detour's builder reads
struct TileMeshHeader {
    float mMinHeight, mMaxHeight;
    std::uint32_t mVertices, mPolygons, mDetailVertices, mDetailTriangles;
};
class TileMesh {
public:
    static std::optional<TileMesh> parse(Misc::ByteBuffer bytes);       // checks every count and index
    bool isEmpty() const;                       // nothing to walk on, which is an answer and is kept
private:
    Misc::ByteBuffer mBytes;                    // the only allocation
};

enum class BuildError : std::uint8_t { OutOfMemory, TooManyPolygons, RecastFailed };
Result<TileMesh, BuildError> buildPolygons(const VoxelField&, std::span<const WaterPlane>, const AgentVoxels&,
    const BuildSettings&);

// tile/tilebytes.hpp: a tile as Detour takes it, in Detour's own memory
struct TileBytes { std::unique_ptr<std::uint8_t[], DetourFree> mData; std::int32_t mSize; };
Result<TileBytes, BuildError> makeTileBytes(const TileMesh&, std::span<const Link>, const AgentVoxels&,
    TilePosition, const BuildSettings&);
```

### The scene

```cpp
// scene/scene.hpp
struct ObjectShape {                            // each keeps the instance that owns it alive
    std::shared_ptr<const btCollisionShape> mGround;
    std::shared_ptr<const btCollisionShape> mAvoid;                     // null for none
};
class Scene {
public:
    class Edit {                                // holds the scene's lock; every change is a member of it
    public:
        void add(ObjectId, const ObjectShape&, const btTransform&, ObjectPlacement);
        void move(ObjectId, const btTransform&);                        // its avoid shape with it
        void remove(ObjectId);
        void setLinks(ObjectId, std::span<const Link>);                 // none takes them away
        void addHeights(osg::Vec2i cell, std::int32_t cellSize, const HeightfieldShape&);
        void removeHeights(osg::Vec2i cell);
        void addWater(osg::Vec2i cell, std::int32_t cellSize, float level);
        void removeWater(osg::Vec2i cell);
        void settle(std::chrono::nanoseconds elapsed);                  // of the world's time
    };
    Edit edit();
    TileRange getRange() const;
    std::optional<TileGeometry> gather(TilePosition) const;             // none where nothing stands
};
```

A change without the lock does not compile, and an object's avoid area is a field of the object, so it moves with it.

### The mesh

```cpp
// mesh/navmesh.hpp: Detour's mesh and query of one size, under a lock of its own
class NavMesh {
public:
    bool holds(TilePosition) const;             // has the tile, or knows it has nothing to walk on
    Result<std::monostate, BuildError> put(TilePosition, TileBytes);    // made before the lock is taken
    void putEmpty(TilePosition);
    void remove(TilePosition);
    Misc::Locked<dtNavMeshQuery> query() const;                         // the library's own queries alone
};
```

### The schedule

```cpp
// navigator/tileschedule.hpp: no thread, no clock
using SizeMask = std::uint32_t;                 // a bit a size: 32 at once, and one more is refused as unsupported
struct TileJob { TilePosition mTile; SizeMask mSizes; };

class TileSchedule {
public:
    void centre(TilePosition player);           // what falls out of the range is no longer wanted
    void post(TilePosition, SizeMask sizes, SizeMask absent, TimePoint now);    // absent: whose mesh lacks it
    std::optional<TileJob> take(TimePoint now); // what a wait stands on first, then the nearest
    void finish(const TileJob&, SizeMask held, TimePoint now);          // held: whose mesh has it now
    std::size_t expedite();                     // takes a wait's tiles out of their delay: how many are left
    std::optional<TimePoint> getNextDue() const;
};
```

It holds the tiles round the player in one flat array, at most 41 by 41. A tile posted while it is at work waits for
that job to end, and one job then does all that was posted meanwhile.

```cpp
// navigator/area.hpp: one worldspace's meshes and the work on them, under one lock
struct Walker { AgentVoxels mSize; std::uint32_t mUsers; std::shared_ptr<NavMesh> mMesh; };
struct Area { std::mutex mMutex; TileSchedule mSchedule; std::array<Walker, 32> mWalkers; };
```

Another worldspace is another `Area`. A worker keeps the area and the meshes of the job it took, so a job that outlives
them ends in meshes nobody reads.

### The store

```cpp
// store/tilekey.hpp: the ground is digested once for all sizes
ContentStore::Key digestGeometry(const TileGeometry&, const BuildSettings&);
ContentStore::Key makeTileKey(const ContentStore::Key& geometry, const AgentVoxels&);

// store/tilestore.hpp
enum class EntryKind : std::uint32_t { Tile, Place, Index };
struct StoredTile { ContentStore::Key mKey; TileMesh mMesh; };
struct IndexedTile { ContentStore::Key mKey; std::uint32_t mPlace; };
struct TileIndex {
    std::vector<ContentStore::Key> mPlaces;
    std::vector<IndexedTile> mTiles;            // sorted by key, an equal tile once
};
class TileStore {
public:
    explicit TileStore(const std::filesystem::path& directory);
    bool readIndex(const ContentStore::Key& content);                   // whether this content is prepared
    void writeIndex(const ContentStore::Key& content, TileIndex index);
    bool holdsPlace(const ContentStore::Key& place);
    void writePlace(const ContentStore::Key& place, std::span<const StoredTile>);
    bool read(const ContentStore::Key& tile, std::vector<StoredTile>& found);   // with all of its place
    void write(const ContentStore::Key& tile, const TileMesh&);
};
```

- `Tile` is one tile, written in play. `Place` is all a bake made of one place, in one file. `Index` says which place
  holds a tile, and that the bake for this content is done. It stays in memory: 4 MB on vanilla, 13 MB on the Repack.
- **A place is read whole, once**: the first tile asked of it brings the rest into the memory cache.
- A tile is found by its content in each, so a stale or missing file costs a build and never gives a wrong tile.

### The navigator

```cpp
// navigator/navigator.hpp: no interface and no stub, as one that is off supports no size
class Navigator {
public:
    Navigator(const Settings&, TileStore*, Resource::CacheBudget&, const Clock& = steadyClock());  // null: no disk
    Scene::Edit edit();
    void enter(Scene::Edit&, ESM::RefId worldspace, const std::optional<CellGridBounds>&, const osg::Vec3f& player);
    void update(Scene::Edit&, const osg::Vec3f& player);                // posts what changed and what came in range
    bool addAgent(const AgentBounds&);                                  // false for a size not supported
    void removeAgent(const AgentBounds&);
    Misc::JobProgress awaitRequired(std::chrono::milliseconds patience);
    void awaitAll();
    std::shared_ptr<const NavMesh> getNavMesh(const AgentBounds&) const;
    const Scene& getScene() const;                                      // for the debug view
    const Settings& getSettings() const;
    Stats getStats() const;
};

// navigator/queries.hpp: Status is today's; no Detour header leaves the library
struct PathRequest {
    osg::Vec3f mStart, mEnd;
    Flags mInclude;
    AreaCosts mCosts;
    float mEndTolerance;                                                // in the game's units, as every length here
    std::span<const osg::Vec3f> mCheckpoints;
};
Status findPath(const Navigator&, const AgentBounds&, const PathRequest&, std::vector<osg::Vec3f>& path);

// navigator/bakeplace.hpp
struct BakedPlace { ContentStore::Key mPlace; std::vector<ContentStore::Key> mTiles; };     // what the index takes
/// Keys every tile of `tiles` at each size, and builds and writes the place unless the store holds it. None if stopped.
std::optional<BakedPlace> bakePlace(const Scene&, const TileRange& tiles, std::span<const AgentVoxels> sizes,
    const BuildSettings&, TileStore&, const std::stop_token&);
```

The other queries take the same shape. `Scene` in `mwworld` hands its `Edit&` down where it hands a guard today.

### What stands in a cell

In `apps/openmw/mwworld/navigatorcontent.hpp`:

```cpp
/// The ground and water a cell puts into the navigation mesh.
struct NavigatorGround {
    osg::Vec2i mCell;                                           // (0, 0) indoors
    std::int32_t mCellSize;                                     // the int32 maximum indoors
    std::optional<Nav::HeightfieldShape> mHeights;              // none indoors; views `land`
    std::optional<float> mWaterLevel;
};
NavigatorGround makeNavigatorGround(const Cell& cell, float waterLevel, const ESM::LandData* land);

/// The model `ptr` is drawn and collides with, empty for a hidden marker.
VFS::Path::Normalized getSceneModel(const ConstPtr& ptr);

/// Whether an object of `shape` stands in the mesh: one that collides with more than sight, and any swinging door.
bool standsInNavMesh(const ConstPtr& ptr, const Resource::BulletShape& shape);

/// The size everyone paths at outdoors, and a person indoors.
Nav::AgentBounds getDefaultAgentBounds();

/// Each size an actor of `interior` paths at, once: the default, those placed there, and all its lists can spawn at
/// any level. Leaves out what the navigator does not support.
std::vector<Nav::AgentVoxels> collectAgentSizes(const CellStore& interior, const ESMStore& store,
    const Nav::BuildSettings& settings, Resource::BulletShapeManager& shapes, const VFS::Manager& vfs);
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

### The bake

In `apps/openmw/mwworld/`:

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
        const Nav::Settings& mSettings;
        Nav::TileStore& mTiles;                                         // outlives this
        std::size_t mHands;                                             // every usable CPU but one
    };
    explicit NavMeshPreparation(const Setup& setup);
    ~NavMeshPreparation();                                              // stops each hand after its tile
    Misc::JobProgress await(std::chrono::milliseconds patience);        // places done, of all
    void finish(const ContentStore::Key& content);                      // once all are done: writes the index

private:
    const Setup mSetup;
    const std::vector<NavMeshPlace> mPlaces;
    std::vector<Nav::BakedPlace> mBaked;                                // one a place, each written by its hand
    Resource::BulletShapeManager mShapes;                               // held to the game's cache budget
    std::mutex mReading;
    std::atomic<std::size_t> mNext = 0;
    std::vector<std::jthread> mThreads;                                 // last: joined first
};

// worldimp.hpp: Engine calls it after prepareContent
void prepareNavigation(Debug::Level maxRecastLogLevel, Loading::Listener& listener);
```

```
World ── owns ── Nav::TileStore                   declared before the navigator, so it goes after it
  ├─ prepareNavigation
  │    nothing where the navigator or its disk cache is off, a quit was asked, or readIndex(content)
  │    └─ NavMeshPreparation                      lives for the call, under awaitOnScreen
  │         each hand: take a place
  │                    ├─ load its cells          CellStore of its own, under mReading
  │                    ├─ sizes                   collectAgentSizes indoors, else the default
  │                    ├─ ground, shapes          a Nav::Scene of its own
  │                    └─ bakePlace ─► Nav::TileStore
  └─ init ── Nav::Navigator                       borrows the store
       ├─ owns   Scene, the memory cache, the threads
       └─ shares Area with the job at work        a worldspace may be left while its tile is built
```

## Seeing it

**The overlay is there already.** The console's `tnm` draws the mesh in the ray tracer, by a raster pass after the
upscaler that tests against the trace's own distance. Walls hide it and nothing ghosts. What it needs:

- **Colours that say something**: ground, water, doors and pathgrid links each their own, where ground is white today.
- **Lines two pixels wide, over the fill**, and a faint trace of what a wall hides.
- **Tiles kept on the card.** Today the whole mesh is flattened again each frame.

In `openmw-rtxtool view`:

| key | does |
|---|---|
| N | shows or hides the mesh and the walkers' paths |
| Z, X, C, V | sends the smallest, a person, the largest of this place, the largest of all to the crosshair |
| Shift with the same | stands that one at the crosshair |
| Backspace | takes them all away |

- **The path is drawn before the walk**: while the mesh shows, each walker's path to the crosshair follows the view.
  Most faults show there with nobody walking.
- **The mesh drawn is that of the walker last sent.**
- **The sizes come from the content that is loaded**, so a mod's giant is found without naming it.
- **A finished walk prints a line** that `files/rtx/walks.cfg` takes, so a fault found by hand becomes a test.

## Trying it without a hand

A verb, `nav`:

1. **It asks the mesh every edge of Morrowind's own pathgrids**, for each size, in every cell, and nobody walks. The
   links that carry those edges into the mesh are left out of the question. An edge may fail for good reason, so the run
   fails on what got worse against `--against`, and on a large walker that passes where a small one does not.
2. **It walks the few legs that matter**: from each door's landing to the nearest node, across each pathgrid, and
   `walks.cfg`. Each ends as arrived, stuck or out of time, beside what the mesh had said.

## Tests

- **Scenes in a table, measured in voxels**, with the walkable squares worked out by hand. For a person, radius 7,
  height 20 and climb 5:

| scene | expected |
|---|---|
| a doorway 14, 15, 16 wide | 0, 1, 2 columns open |
| a ceiling at 19, 20 | shut, open |
| a step of 5, 6 | joined, not joined |
| a slope of 45°, 47° | open, shut |
| each of these across a tile's border | the same squares as inside a tile |
| an avoid area whose object moves | the area moves with it |

- **Properties on random boxes**: two builds are equal byte for byte; the order objects came in does not matter; at one
  height a narrower walker's floor holds a wider one's; a path never leaves the mesh, nor comes nearer a wall than the
  body by more than the contour's allowed error; a block parses back to itself.
- **The schedule against a plain model**, over random orders of post, take, finish and a player who moves: no tile is at
  work twice, and none posted is forgotten.
- **Old against new, over captured cells**, square by square, then by paths. Every difference is given a reason. It goes
  with the old code.
- **A fuzz target for `TileMesh::parse`.**
- **No allocation in a warm build or query**, held by a test. Benchmarks a stage, a query and the block.

## Decisions

**The mesh**

- **One bare mesh is tried for speed before the rebuild, and a mesh a size is what stands if it misses** *(user)*.
  Unity, Godot, Unreal and CryEngine keep a mesh a size; the nearest published work to the other is the
  [Explicit Corridor Map](https://arxiv.org/abs/1701.05141). Refused: a mesh a size now and the round later, which
  writes three parts twice and bakes every player's tiles again.
- **Not one mesh with sizes marked in it.** A person's search takes three to six times as long, 1% of paths are lost,
  and every creature is rounded to one of three or four sizes.
- **Stages over plain data, no entity system.** What varies is a tile, and there are at most 1,681 round the player.
- **A size too wide for the border paths at the widest that fits.** Today its tiles do not join.
- **A path may come nearer a wall than the body by the contour's error, 1.3 voxels, as today.** Now a test holds it to
  that. A smaller error means more polygons, and is a setting to measure once the stages are in.
- **Detour keeps 32-bit references.** The busiest tile of vanilla's bake has 140 polygons, and every reference is used
  under the lock that made it.

**The schedule**

- **The mesh is still asked whether it holds a tile** *(user)*, as `docs/navigator.md` has it. The schedule notes the
  answer for the length of a job, which is as long as it can hold. Refused: a state kept a tile, present or empty, which
  is upstream's second count again.
- **No revision a tile.** Every change is posted, and a post never joins a job already at work, so a build is never
  older than the last change. Refused: a wanted and a held revision, two more copies to keep in step.
- **One array takes the place of the queues**, the heap of delayed jobs and the held ones among them. A look for the
  next job reads 1,681 slots, beside a build of milliseconds.
- **A job is of an area's tile**, where it was of a mesh's. It keeps what that decision was for: no job of a mesh that
  is gone is taken for one of its successor's.
- **The navigator's thread is not lowered** *(user)*. With every core busy and every tile stored, no frame waited for a
  tile. On a handheld a flight's median frame grew by 0.6 to 0.9 ms, as more tiles are built while it flies. Refused:
  below normal, which cost the handheld the same and fell behind where tiles were missing. Refused: raising the thread
  while a frame waits, which Linux does not let a thread in the idle class do.
- **The game goes on asking for tiles at the loaded grid's edge.** They are built in the background and nothing waits
  for them. Refused: asking only for tiles whose cells are all loaded, which cuts the mesh at about 6,190 units where
  actors move out to 7,168.

**The store**

- **A place's tiles are one file, and play still writes a tile a file.** Unreal cuts its mesh by place too. Refused:
  one large pack, which must be rewritten or grow; tiles shared across the world, as packing saves the same without it.
- **An index in memory finds a tile's place.** Refused: asking by the cell a tile lies in, which carries the cell
  through the scene, the job and the store.
- **A place is named by its tiles' keys**, so after a content change the places that did not change are found and not
  written again. A place that did is baked whole.
- **LZ4 at its high setting for a bake.** zstd saves 19 MiB more on vanilla, and is a second codec for the store.
- **The index stands for "prepared"**, under a key of the tile's version, the settings, the default size, and the stamps
  of the content files and of every model that a colliding record or an actor names: 4,318 on vanilla and 30,397 on the
  Repack. It is written last. A wrong stamp costs a build, never a wrong tile.

**The bake**

- **The whole world is baked** *(user)*. Refused: interiors and the ground around arrivals alone, a quarter to a third
  of the time, which leaves the open country to be built as it is crossed.
- **Creatures' sizes are baked where the creatures are** *(user)*, if there is a mesh a size. Entering a room waits for
  every size in it, and 27 of 74 interiors visited held one that is not a person's. Refused: every size in every room,
  21 more of them on vanilla, nearly all for tiles never asked. Refused: a person's size alone, which leaves those
  rooms waiting.
- **A place is loaded as the game loads it.** The tiles centred in a cell lie well inside its nine, so none is cut off
  at an edge. Refused: the whole exterior in one mesh, as the tool has it, which makes other tiles near a cell's edge
  and holds every shape of the world at once, 3.6 GiB at the Repack's peak.
- **A hand does a place from end to end.** What is held is at most a place a hand. Refused: one thread that gathers for
  the rest, which needs a queue and a bound for it, and was still gathering when the measured bakes ended.
- **Cells are read through the game's `CellStore`**, so moved and deleted references follow the game's reading. An ESM4
  cell is left to play: loading one registers its objects with the world.
- **The shapes are held to the game's cache budget**, which a thread of its own keeps on the loading screen too.
- **After a content change every place is gathered again.** Refused: a record a place, since one new plugin can change
  any record and so any place.
- **World code owns the preparation, not the renderer**: the tiles are the game's, whichever renderer runs.

**The move**

- **A new library, `components/nav`, takes the place of upstream's folder** *(user)*.
- **The old folder is deleted, and its files that hold behaviour stay off the kept-deleted list**, so an upstream fix
  arrives as a conflict and is carried over by hand. Upstream made 23 changes there in the past year, 9 of them to the
  navigator itself. Refused: a rewrite in place, where a fix can merge cleanly into code whose meaning changed.
- **The tool, its launcher tab and its protocol go** *(user)*, as the content store refused a launcher tab for a second
  route. Upstream made 20 commits to the tool in the past year, which the kept-deleted list absorbs, and 12 to the
  launcher page, which conflict by hand. Refused: hiding the tab alone, which leaves the page starting a program that is
  gone.
- **They go before the rebuild**, so nothing that is to be deleted is carried through it. No release is made between
  that batch and the bake.

**Trying it**

- **`nav` asks and walks.** Asking covers every cell in a short run, and cannot see a creature stuck on what the mesh
  calls open. Walking sees that, and is too slow for every edge.
- **The mesh is not traced geometry.** The denoiser and the upscaler would blur it, and it cannot hold lines. Nor has it
  an acceleration structure with rays of its own, which needs the raster pass for the lines all the same.
- **The path's tolerance is read in the game's units**, as the Lua reference and the callers in pursuit and combat mean
  it. Read in the mesh's, a script's 1 is 34 today.

## Plan

Each batch leaves the build and the tests green, and what it changes of upstream's goes into `.notes/UPSTREAM.md`. From
batch 6 on, `./omw release tour` over a full store and the `nav` verb's record are compared before and after.

1. **The round on the bare mesh**, in a throwaway tree. Its answer sets the form of batches 7, 8, 10 and 11, and this
   document is brought to it before batch 2.
2. **Faults that stand alone**, each with a failing test first: the lock held while a tile is made, the avoid area lost,
   the tile over the limit, the dodge that never changes, the tolerance in the wrong units, the thread's priority.
3. **The tool goes**: `apps/navmeshtool`, `components/navmeshtool`, `generatenavmeshtile.*`, `recastmeshprovider.hpp`,
   the launcher tab with its process handling, their CMake and install lines, and the tests that
   drive them. The paths go on `.github/kept-deleted.txt`.
4. **Eyes**: the overlay's colours and lines, the keys and the walkers.
5. **The `nav` verb**, asking and walking. The rest is judged by it.
6. **Moves and names alone**: `components/nav`, `JobProgress`, `awaitOnScreen`. No tile's key changes.
7. **The stages**, with their tests, held against the old build over captured cells. The tile's version goes up here,
   with the block and the tile-local ground.
8. **The scene, the schedule and the area**: `Edit`, a job for all sizes, `Navigator` without its interface. The old
   containers go, and with them the triangles that went stale.
9. **The one rule**: `getCollisionType`, `loadObjectShape`, `loadActorShape`, `getActorHalfExtents`, `getSceneModel`,
   `navigatorcontent`, with the scene and the physics calling them. No tile's key changes: a vanilla tour over a store
   it has filled builds no more tiles after than before.
10. **The store**: `Place` and `Index` entries. Equal tiles are written once; a file cut short is a miss.
11. **The bake**: the store lent by `World`, `bakePlace`, `NavMeshPreparation`, the engine's call.
    - A cell set gathered by the scene and by a hand gives the same keys: flooded, dry, without land, with a fixed
      light, a carried light, a swinging door, an avoid shape, a moved and a deleted reference.
    - An interior gives its sizes: none but the default, a placed creature, a scaled one, a list, a list in a list, one
      that names itself, one the navigator does not support.
    - A second start builds nothing; a stopped one resumes; a changed model bakes only the places it stands in.
    - The exterior places' tiles cover the land once: no tile belongs to two cells, and none between two is left out.
12. **Proof**: a tour over a fresh preparation builds no tile indoors, and outdoors only tiles that touch a cell not
    loaded, or that an object in one reaches into. With every core busy no leg stops for a tile. The preparation is
    timed on the laptop, the handheld and Windows, with its peak memory on the Repack.

When it lands, `docs/navigator.md` takes the decisions, in place of those on the queues, and `docs/memory.md` the new
names. "The running game goes on writing the navigator's tiles" stays, its refusal narrowed to a bake of every size.
