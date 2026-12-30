# Proposal: the navigator rebuilt, and its tiles prepared on the loading screen

The navigator finds good paths, is hard to change, and builds its tiles while the player waits. Over an empty store, 18
of a vanilla tour's 93 legs stopped on "Building Navigation Mesh", the longest for 2.5 s. This rebuilds it as stages
over plain data, then prepares every tile on the loading screen of the first start.

The figures are in `docs/research/`, in the files dated 2026-12-30: `one-navmesh-or-several`, `one-navmesh-made-fast`
and `baking-the-navigators-tiles`. *(user)* marks a decision the user made.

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
- **The stored tile is Recast's memory written out**, a file each: 656 MiB on vanilla, most of it the unused end of each
  file's last block, for what fits in about 120.
- **A far goal on land can be lost.** Detour gives up after 2,048 nodes. Over four blocks of land, 3 to 8% of the paths
  that exist were not found, and most of the time went into goals that nothing leads to.
- **It is no library.** Settings include its types and it includes settings, and `misc/guarded.hpp` pulls Detour into
  files that log a string.

**Around it:**

- **What stands in a cell's mesh is written down twice**, in the scene and in `openmw-navmeshtool`, and the two differ.
  The tool files water indoors at the wrong position, so no flooded interior matches what the game asks for. It leaves
  out fixed lights and open sea.
- **The tool gathers another neighbourhood than the game.** The game builds a tile from the nine cells it has loaded,
  the tool from the whole world, so an object reaching in from a tenth cell makes another tile.
- **The bake is a second route.** Content is prepared on the loading screen; tiles need a button on a launcher tab.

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
| vanilla | about 5 s | 69 to 89 s | 656 MiB | about 120 MiB |
| vanilla, a handheld | not measured | 398 s | | |
| Fullrest Repack | about 320 s | 270 s | 2.2 GiB | about 0.4 GiB, by vanilla's ratio |

The times are of today's build, from a high-end laptop with other work running where no machine is named. Loading nine
cells a place adds an estimated 2%, and the creatures' sizes an estimated 15% on vanilla before the sizes share their
voxels. A later start with changed content took 4.0 s on vanilla, 7.2 s on the handheld and 19.6 s on the Repack.

## A mesh for each size

**Each size keeps a mesh of its own** *(user)*. One mesh for every size was tried first, and it is exact and fast
enough. It is refused for three reasons:

- **It is still one mesh a height.** Headroom and swimming depth change the floor itself. A room of vanilla's tour holds
  1.62 sizes on average, of 1.51 heights, so it builds 7% fewer meshes. Working the height out in play looks possible
  for headroom and was not tried; for water, the shore has to be made again for each height.
- **It takes about a hundred times the memory**: some 300 MiB for the land around a player, against 3.
- **The search, the lines, the rays and the random points would be ours to keep**, where Detour's serve now.

What it gave is paths that never graze a wall, and land searched in half the time.

**Two things learned from it are taken up:**

- **Every query may visit 8,192 nodes**, for 2,048 today.
- **Each polygon knows its island**: all that a walker can get to from it, for what that walker may use. A goal on
  another island is known without a search. Most callers want the whole path or none, and are answered at once. One that
  goes as near as it can is still searched for, with 1,024 nodes.

| land, one size | today | 8,192 nodes | and islands |
|---|---|---|---|
| paths lost, of 12,000 questions: a person, large | 400, 892 | none | none |
| mean | 126, 95 µs | 294, 206 µs | 96, 84 µs |
| the worst | 0.35, 0.32 ms | 2.1, 1.1 ms | 1.5, 1.0 ms |

The questions lay up to three cells apart, over ground and water with no links. The trial searched for every goal out of
reach, so its last column should come out lower.

**The worst search grows about fourfold**, for a far goal that today is mostly given up on. The game asks for less: a
package's path is cut at one cell's length.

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

`BuildSettings` is today's `RecastSettings` renamed, its log level kept, `TileRange` today's `TilesPositionsRange`, and
`TimePoint` the steady clock's. A type not declared here keeps its present form.

```cpp
// misc/result.hpp: a value or an error, standing in for C++23's std::expected
template <class T, class E> class [[nodiscard]] Result;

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
class VoxelField;                               // Recast's solid field, unfiltered: a filter needs a height or water.
                                                // Its bottom lies on a whole voxel of the world, so a size whose water
                                                // lies lower moves its copy by whole voxels, and the ground stays equal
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

enum class BuildError : std::uint8_t { OutOfMemory, OutOfRange, TooManyPolygons, RecastFailed };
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
// mesh/islands.hpp: a tile's polygons in groups of one area that join inside it, and which groups join across tiles
class Islands {
public:
    void update(const dtNavMesh&, TilePosition changed);                // groups that tile, joins it to its neighbours
    bool areJoined(dtPolyRef, dtPolyRef, Flags include) const;          // a link one way counts as both
};

// mesh/navmesh.hpp: Detour's mesh of one size, and all that is asked of it, under one lock
struct MeshQueries {
    dtNavMeshQuery mWhole;                      // 8,192 nodes
    dtNavMeshQuery mNearest;                    // 1,024, for a goal on another island
    Islands mIslands;
};
struct TilePuts { TilePosition mTile; std::uint32_t mPuts; };           // how often the tile was put
class NavMesh {
public:
    bool holds(TilePosition) const;             // has the tile, or knows it has nothing to walk on
    [[nodiscard]] std::optional<BuildError> put(TilePosition, TileBytes);   // made before the lock is taken
    void putEmpty(TilePosition);
    void remove(TilePosition);
    Misc::Locked<MeshQueries> query() const;                            // the library's own queries alone
    void collectTiles(std::vector<TilePuts>&) const;                    // for the debug view, to redraw what changed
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
    void collectSizes(std::vector<AgentBounds>&) const;                 // those in use, in order, for the debug view
    const Scene& getScene() const;                                      // for the debug view
    const Settings& getSettings() const;
    Stats getStats() const;
};

// navigator/queries.hpp: FoundPath and Status are today's; no Detour header leaves the library
enum class Reach : std::uint8_t { Goal, Nearest };                      // the whole path or none, or as near as it gets
struct PathRequest {
    osg::Vec3f mStart, mEnd;
    Reach mReach;
    Flags mInclude;
    AreaCosts mCosts;
    float mEndTolerance;                                                // in the game's units, as every length here
    std::span<const osg::Vec3f> mCheckpoints;
};
FoundPath findPath(const Navigator&, const AgentBounds&, const PathRequest&, std::vector<osg::Vec3f>& path);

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

/// Whether an object of `shape` stands in the mesh: one an actor collides with.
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

// mwphysics/actorshape.hpp, which stands: loadActorShape and getActorHalfExtents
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

**The overlay is there already.** The console's `togglenavmesh` draws the mesh in the ray tracer, by a raster pass after
the upscaler that tests against the trace's own distance. Walls hide it, but for a faint trace of its lines, and
nothing ghosts.

In `openmw-rtxtool view`:

| key | does |
|---|---|
| N | shows or hides the mesh, with the paths of the walkers and of the actor chosen |
| Shift and N | shows or hides the path of every active person and creature |
| Z, X, C, V | sends the smallest, a person, the largest of this place, the largest of all to the crosshair |
| Shift with the same | stands that one at the crosshair |
| Backspace | takes them all away |

- **The path is drawn before the walk**: while the mesh shows, each walker's path to the crosshair follows the view.
  Most faults show there with nobody walking.
- **The mesh drawn is that of the actor chosen**: the walker last sent, or whoever the crosshair last rested on. It
  stays chosen when the crosshair moves off, and its path is drawn brighter. Indoors that shows its own size's mesh.
  Outdoors everyone paths at one size, so only the path changes.
- **The sizes come from the content that is loaded**, so a mod's giant is found without naming it.
- **A finished walk prints a section** that `files/rtx/walks.cfg` takes, so a fault found by hand becomes a test.

### The paths of everyone else

The console's `tap` draws them. `ActorsPaths` goes over the active actors each frame, reads the path of the package
each is at (`PathFinder::getAnswer`), and refills one list of lines. It keeps nothing of an actor. Whom it shows is one
value on `RenderingManager`, `NavigationView`, which the console and the harness's keys both set.

| path | drawn |
|---|---|
| on the mesh | green |
| over a pathgrid link too | the links' own colour |
| as near as the mesh gets | yellow |
| from the pathgrid, as the mesh had no way | orange |
| straight on, as there is no mesh | red, dashed |
| straight by choice | grey, dashed |
| not found | a red cross at the actor, and a thin red line to its goal |

- **A dashed leg is one nobody looked a way for.** The AI adds such a leg to any path that ends over 100 units short,
  so a green path may end in dashes.
- **A red cross on an idle wanderer** means the random spot it last tried had no way to it, which is no fault by itself.
- **The window's title says it in words**: who is chosen, its size, how its path was found and how long it is. While
  every path shows, it counts them by origin, so a bad spot is noticed before it is seen.

## Trying it without a hand

A verb, `nav`:

1. **It asks the mesh every edge of Morrowind's own pathgrids**, for each size, in every cell, and nobody walks. The
   links that carry those edges into the mesh are left out of the question. An edge may fail for good reason, so the run
   fails on what got worse against `--against`. It names each edge a large walker passes and a small one does not.
2. **It walks the few legs that matter**: from each door's landing to the nearest node, across each pathgrid, and
   `walks.cfg`. Each ends as arrived, given up, stuck or out of time, beside how its path was found.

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
| a walker of radius 13, 14 and 40 across a tile's border | 13 as it is, 14 and 40 as 13; the tiles join |
| an avoid area whose object moves | the area moves with it |

- **Properties on random boxes**: two builds are equal byte for byte; the order objects came in does not matter; at one
  height a narrower walker's floor holds a wider one's; a path never leaves the mesh, nor comes nearer a wall than the
  body by more than the contour's allowed error; a block parses back to itself.
- **The schedule against a plain model**, over random orders of post, take, finish and a player who moves: no tile is at
  work twice, and none posted is forgotten.
- **Old against new, over captured cells**, square by square, then by paths. Every difference is given a reason. It goes
  with the old code.
- **Twenty thousand damaged tiles for `TileMesh::parse`**, from a fixed seed, under the sanitizer too.
- **No allocation in a warm build**, held by a test once a worker keeps its buffers (batch 7), and none in a warm query
  (batch 8), with a benchmark of the query.

## Decisions

**The mesh**

- **A mesh a size** *(user)*, as the field has it. Recast's author
  [advises it](https://groups.google.com/g/recastnavigation/c/4iMNK-lOQZM), and
  [Unity](https://docs.unity3d.com/Packages/com.unity.ai.navigation@2.0/manual/NavMeshSurface),
  [Godot](https://docs.godotengine.org/en/4.5/tutorials/navigation/navigation_different_actor_types.html),
  [Unreal](https://forums.unrealengine.com/t/how-do-i-set-up-navmeshes-for-characters-of-different-sizes/280867) and
  [CryEngine](https://www.cryengine.com/docs/static/engines/cryengine-3/categories/1114113/pages/1048689) do it.
  Refused: one mesh for every size, for the reasons under "A mesh for each size". The nearest published work, the
  [Explicit Corridor Map](https://arxiv.org/abs/1701.05141), takes any width and fixes the height too.
- **Sizes are exact, not rounded into classes.** Rounding is the
  [usual answer](https://arongranberg.com/astar/docs/multipleagenttypes.html) to many sizes, and it turns a creature
  away from gaps it fits. A vanilla room holds too few to need it.
- **Islands are kept as groups a tile, joined across tiles**, as
  [0 A.D.](https://raw.githubusercontent.com/0ad/0ad/master/source/simulation2/helpers/HierarchicalPathfinder.h) keeps
  regions a chunk. A changed tile is grouped again and joined to its neighbours, and then the groups alone are numbered,
  a few a tile. Refused: numbering every polygon again, which held the mesh for up to 0.9 ms on land in the trial, with
  a frame's query behind it.
- **The islands are numbered for each set of flags asked for**, sixteen at most, as 0 A.D. has a map a passability
  class. The game asks for a path without pathgrid links first and with them second. One numbering for both would call
  a goal that only a link leads to joined, and the first search would run to its end.
- **An island may claim too much and never too little.** A link one way counts as both. The search then finds no way, as
  today.
- **A path is searched for whole, in the frame that asks.** Refused: the path queue of
  [Detour's crowd](https://github.com/recastnavigation/recastnavigation/blob/main/DetourCrowd/Source/DetourCrowd.cpp),
  which spreads searches over updates at 100 steps each. An actor would walk on with no answer, which changes every AI
  package upstream owns, for a search the game's own distances keep short.
- **Not one mesh with sizes marked in it.** A person's search takes three to six times as long, 1% of paths are lost,
  and every creature is rounded to one of three or four sizes.
- **Stages over plain data, no entity system.** What varies is a tile, and there are at most 1,681 round the player.
- **A size too wide for the border paths at the widest that fits.** Today its tiles do not join.
- **A path may come nearer a wall than the body by the contour's error, 1.3 voxels, as today.** Now a test holds it to
  that. A smaller error means more polygons, and is a setting to measure once the stages are in. The trial counted
  small walkers on land that came nearer by over three voxels. No polygon allows it: over 83 million squares on land and
  in caves, at five sizes, none reaches more than one square past the voxels left open, and none joins ground that the
  voxels keep apart.
- **The debug view alone reads how often a tile was put.** It draws again only what changed, and Lua's
  `UpdateFrequency` mode shows the number. The schedule does not know it.
- **The dumps to files go**, with their six settings: the overlay shows a mesh where it lies. Refused: keeping them for
  RecastDemo, a second way to look at the same tile.
- **Detour keeps 32-bit references.** The busiest tile of vanilla's bake has 140 polygons, and every reference is used
  under the lock that made it.

- **A tile's block holds its arrays as Detour's builder reads them**, six corners a polygon whatever the setting. A
  narrower row would save a little on disk and need a second layout in memory.
- **A block is checked when it is read, and never again.** `TileMesh::parse` checks every count and index, so a file
  that rotted is a miss and not a crash inside Detour.
- **Equal ground makes one tile wherever it lies.** The key names no place and no worldspace, as the ground is laid out
  from the tile's own corner. Heights stay the world's, since water and links are told in them.
- **The voxels' bottom lies on a whole voxel of the world.** The same floor is then cut the same whatever lies under
  it. Where a floor used to be cut by what lay lowest in its tile, its height moves by up to a voxel. A steep way that a
  voxel decides may go either way. Moved by fifths of a voxel over the whole game, the grid left a person 2,350 to
  2,366 edges of 77,999 with no way, where the old build left 2,357.
- **A room's water covers all of it, and some edges lose their way to it.** The largest walker loses 54 edges in rooms
  and finds 20, a person 19 and 7. With the water put back over its old quarter, two edges of the whole game differ
  from the build before.
- **A swimmer's depth is rounded down.** Rounded to the nearest, the surface it swims on lay a voxel lower than
  before.
- **The view no longer tells a stored tile from a built one.** Both are the same block, and the stats count the two.
- **Damaged input is tried from a fixed seed in the suite**, twenty thousand blocks a run. Refused: a libFuzzer target,
  as the tree has none and it would run nowhere.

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
- **The game goes on asking for tiles at the loaded grid's edge.** They are built in the background and nothing waits
  for them. Refused: asking only for tiles whose cells are all loaded, which cuts the mesh at about 6,190 units where
  actors move out to 7,168.
- **A change to the scene is a member of `SceneEdit`**, the lock it is made under, and an edit ends before any wait.
- **An edit opened inside another is part of it**, by a lock that nests. Loading a cell runs the game's own code, and a
  creature list places its creature there. A wait inside an edit fails an assert. Refused: an edit handed through every
  call that may place an object, scripts' among them.
- **Adding what is already there replaces it**: land, water or an object under one id. Refused: upstream's way,
  which leaves the first standing.
- **A navigator that is off is the same class with no threads.** Refused: a stub behind an interface.
- **`World` owns the tile store and lends it to the navigator** from this batch on, as the bake needs it too.

**The store**

- **The worker reads a tile itself**, where a thread of its own reads today. A read costs less than the build it saves,
  and one read brings a whole place. Without that thread a job has no second state and goes through one queue. The tour
  on the handheld's card has to bear it out: if waits grow there, the thread stays.
- **A place's tiles are one file, and play still writes a tile a file.** Unreal cuts its mesh by place too. Refused:
  one large pack, which must be rewritten or grow; tiles shared across the world, as packing saves the same without it.
- **An index in memory finds a tile's place.** Refused: asking by the cell a tile lies in, which carries the cell
  through the scene, the job and the store.
- **A place is named by its tiles' keys**, so after a content change the places that did not change are found and not
  written again. A place that did is baked whole.
- **A place is compressed as a tile is, by LZ4 at its normal setting.** One file a place is written and read over ten
  times faster than its tiles apart, and takes a sixth of the disk
  (`docs/research/2026-12-30-one-navmesh-or-several.md`). Refused: LZ4's high setting, 18 times slower to save about
  27 MB on vanilla; zstd, a second codec for the store.
- **The index stands for "prepared"**, under a key of the tile's version, the settings, the default size, and the stamps
  of the content files and of every model that a colliding record or an actor names: 4,318 on vanilla and 30,397 on the
  Repack. It is written last. A wrong stamp costs a build, never a wrong tile.

**The bake**

- **The whole world is baked** *(user)*. Refused: interiors and the ground around arrivals alone, a quarter to a third
  of the time, which leaves the open country to be built as it is crossed.
- **Creatures' sizes are baked where the creatures are** *(user)*. Entering a room waits for every size in it, and 27 of
  74 interiors visited held one that is not a person's. Refused: every size in every room,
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

- **The old files move into the new folders first, each to the part it ends in**, and are rewritten there. A batch then
  reads as a change to them, and an upstream fix still finds the file. The folders are libraries of their own once what
  is in them keeps the rules: today a build includes Bullet and the cache includes the mesh.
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
- **What is asked is Morrowind's own pathgrids.** Their edges are the ways the content's makers meant to be walked, in
  every cell and without a hand. The links that carry the same edges into the mesh are left out of the question.
- **A run is judged by an earlier one**, as many edges have no way for good reason: a locked gate, a wide creature in a
  narrow door.
- **A way that a larger creature has and a smaller has not, between the same two places, fails a run by itself.** The
  places are those the larger was found at. All 76 edges of the game open to a larger creature alone were nodes inside a
  pillar or off the floor: each looks for the floor within four times its own size, and the smaller did not reach it.
- **`nav` hosts the game itself, beside the session the other verbs share.** A session measures the frames of the stops
  it stands at, and here a frame is only what the game takes to change cells or to move a walker on.
- **The legs of a cell are worked out from its doors and its pathgrid**, so a mod's cells have legs too. Those written
  by hand are the ones that show how a path was found.
- **Two origins have no leg.** A path that ends as near as it gets is asked for by a pursuing guard alone, and no mesh
  at all needs the navigator off.
- **The mesh is not traced geometry.** The denoiser and the upscaler would blur it, and it cannot hold lines. Nor has it
  an acceleration structure with rays of its own, which needs the raster pass for the lines all the same.
- **Everyone's paths can be seen, by how each was found, and an actor aimed at shows its mesh** *(user)*.
- **A path keeps what it was asked for as one value**, `PathAnswer`: the origin, the goal, whether its last leg is
  blind, and whether its walker has arrived. It is there or not as a whole, so a path nobody asked for has no origin.
- **`findPath` says whether a path goes over the pathgrid**, read off the polygons it found. Refused: telling it by the
  flags asked with, as every package but wandering allows the links from the start.
- **The view reads the actors' paths** *(user)*, as the crowd tool of
  [RecastDemo](https://github.com/recastnavigation/recastnavigation/blob/main/RecastDemo/Source/Tool_Crowd.cpp)
  reads its crowd's each time it draws. Refused: more calls that tell the drawer to forget, one for each way a walk can
  end. It costs upstream's merges the calls that go: two of `World`, three in `aipackage.cpp`, one each in `actors.cpp`
  and `scene.cpp`.
- **The chosen few by default, everyone on a key**, as RecastDemo and Unity's
  [overlay](https://docs.unity3d.com/Packages/com.unity.ai.navigation@1.1/manual/NavigationOverlay.html) show the
  selected agents. A town's paths over its mesh cannot be read.
- **The crosshair chooses with no key**, where
  [Unreal](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-gameplay-debugger-in-unreal-engine)
  wants one pressed. The last one aimed at stays, so looking away to follow its path keeps it.
- **A line is a quad worked out in the vertex stage.** Vulkan's wide lines are a feature a device may lack, and a
  geometry stage is slow on some. Hidden lines keep 15% of their alpha and hidden faces nothing, as the ground hides
  most of a mesh and its fill would tint the whole picture.
- **What holds still is kept on the card by its node.** A debug node marked `STATIC` is taken apart once and handed to
  the renderer under a number, a buffer each, until a frame leaves it out. Refused: a list of what came and went, which
  goes out of step on the first frame that is dropped.
- **An origin is told a path, not a point.** Paths come whole from one source, but for the leg added past the end.
- **`togglenavmesh`, `tap` and `setnavmeshnumber` stay**, and set the same view the keys do. The number picks from the
  sizes in use, which the navigator lists, and lets the chosen actor go.
- **A walker is an ordinary creature of the content, told to travel.** Its path is then the game's own, with nothing
  written for the harness between them. It neither greets, fights nor flees, so only the ground turns it aside.
- **A planned path is asked by the package itself** (`AiPackage::lookForPath`), so what is drawn before the walk is what
  the walk will ask. Refused: a question put together by the harness, which would drift from the AI's flags and costs.
- **A walker is measured without being stood**, over every unscripted creature of the content that walks, at the first
  key. Refused: a list of names, which a mod's content would not have.
- **A walk is stuck once ten seconds move it no more than 64 units.** The AI itself gives up on nothing: it dodges for
  as long as it is told to travel.

## Changed

- **A worker keeps the buffers it gathers a tile in, and not those it builds one in.** The gathering runs under the lock
  an edit waits on, and a test holds it to no allocation. Building a tile takes 5 ms, and with all of Recast's memory
  from a stack the worker keeps it took the same: 4.97 ms against 4.99 alone, 6.28 against 6.30 with twelve at work.
  The stack would have held 3 MB a worker for good.

## Found

- **Water a script raises or lowers leaves the mesh as it was.** `SetWaterLevel` and `ModWaterLevel` reach physics and
  the renderer (`World::setWaterHeight`) and never the navigator, so walkers go on by the old water.
- **`--content-cache` does not reach the navigator's tiles.** A harness run told to keep off the game's cache, or to use
  a folder of its own, still reads and writes `navmesh` under the user's cache directory (`makeNavigator`). It joins the
  batch that lends the store by `World`.

## Plan

Each batch leaves the build and the tests green, and what it changes of upstream's goes into `.notes/UPSTREAM.md`. From
batch 5 on, `./omw release tour` over a full store and the `nav` verb's record are compared before and after.

7. **The scene, the schedule and the area**: `Edit`, a job for all sizes, `Navigator` without its interface. The first
   part is in, as drawn below. Left, each a commit:
    1. A library a folder.

    ```
    Navigator ── owns ── Scene            its own lock, held by an Edit
      ├─ mMutex guards ─ TileSchedule     which tiles are wanted, at work, and due
      │                  Walker[32]       a size, how many use it, its NavMesh (shared with the job at work)
      ├─ NavMeshTilesCache, NavMeshTileStore
      └─ workers: take ─► Scene::gather ─► key ─► cache, store, or fillVoxels once and buildPolygons
                  ─► makeTileBytes ─► NavMesh::put ─► finish
    ```

    ```cpp
    // tile/tilearea.hpp: the tiles wanted: a circle about the player, cut to what is loaded
    struct TileArea { TilePosition mCentre; std::int32_t mReach; TileRange mLoaded; bool contains(TilePosition) const; };
    // tile/tilewindow.hpp: a flat array round the centre, a slot a tile, found by the remainder
    template <class T> class TileWindow;
    // scene/shapeparts.hpp: a collision shape as it stood when it was told: each part, its pose, scale and area
    struct ShapePart { const btCollisionShape* mShape; btTransform mTransform; btVector3 mScaling; AreaType mArea; };
    // scene/collecttriangles.hpp: a part's, and a land's, triangles that reach a tile
    ```

    - **Locks nest one way**: an edit's, the navigator's, a mesh's. A worker holds one at a time but as it finishes.
    - **A mesh is told the area**, and lets go at once of what fell out of it. A worker takes those tiles out of Detour's
      mesh, and a tile finished too late is not put.
8. **Islands and the larger search**: `Islands`, `MeshQueries`, and `Reach` in place of the AI's `PathType`.
   `max nav mesh query nodes` goes to 8,192.
    - Two floors apart are two islands; a tile, a door or a pathgrid link between them makes one; taking it away, two.
    - A floor only a pathgrid link leads to is another island without `Flag_usePathgrid`, and the same with it.
    - Over random orders of tiles put and taken, `areJoined` agrees with a flood over the polygons.
    - Goals on land are held against a flood over the voxels, and none a person can reach is lost.
    - A tile leaves scraps of up to 60 squares apart from floor its voxels join, about one in two tiles on land. Each is
      joined through the tile beside it, or is traced to its cause.
    - Timed on land: a tile's update of the islands, and the worst search within one cell.
9. **The one rule**: `getCollisionType`, `loadObjectShape`, `getSceneModel`, `navigatorcontent`, with the scene and the
   physics calling them. No tile's key changes: a vanilla tour over a store it has filled builds no more tiles
   after than before.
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
