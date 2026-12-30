# Proposal: the navigator rebuilt as stages over plain data

The navigator finds good paths and is hard to change. Building a tile is tied up with threads and locks, so nothing
tests how wide a doorway must be. Every size of creature repeats work that is the same for all, and a tile costs three
times its size on disk. The figures are in `docs/research/2026-12-30-one-navmesh-or-several.md`.

This lands before `proposal-navmesh-preparation.md`: it changes what a tile is, which would throw that bake away.

## What is wrong

- **What state a tile is in has no home.** It is spread over about fourteen containers under eight locks, and half of
  `docs/navigator.md` is rules that keep them in step. One gap is known: a change that comes while a tile's triangles
  are gathered can be lost.
- **A size starts too early.** Gathering triangles and filling voxels take over 40% of a build indoors and are the same
  for every size, but each size's build does them again.
- **A build cannot be tested alone.** Width, headroom, step height, slope and the seam between two tiles are held by no
  test.
- **A write says whether it holds the lock by a pointer** that is null when it does not, in 48 lines of headers.
- **The stored tile is Recast's memory written out**, a file each: 656 MiB on vanilla for what packs into 111.
- **It is no library.** Settings include its types and it includes settings; `misc/guarded.hpp` pulls Detour into files
  that log a string; `sceneutil` draws its insides.

What is good stays: Recast and Detour, the store found by content, the budget, objects held where they rest, and the
order in which a wait is served.

## What changes

```
main thread     Scene ── objects at rest, land, water, links; a revision a tile
                  │ gather
worker          TileGeometry ── triangles, sorted; the key is made here, once
                  │ fillVoxels                              only where a size misses the store
                VoxelField ── solid ground, no water
                  │ buildPolygons, for each size            water, headroom, width
                TileMesh ── one block, the same in memory and on disk
                  │ makeTileBytes                           doors and pathgrid links
                NavMesh ── one a size, locked only to swap the tile in
```

- **Each step is a function of what it is handed**, with no thread, lock or clock.
- **A job is a tile, with the sizes that want it.** The sizes share one gathering and one voxel field.
- **One record a tile says where it stands**: absent, queued, reading, building, present or empty, with the revision
  wanted and the revision held. A tile is stale where the two differ, so no change is lost.
- **The bake stores a place's tiles in one file.**

## One mesh for every size

**It is possible and exact, and too slow as tried.** The mesh is the bare floor. Each polygon keeps how wide a body
passes between each two of its openings, and each cell of floor its distance to the nearest wall. A search asks for its
walker's width. Held against the voxels over 150 vanilla interiors:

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

The form below is a mesh a size. The scene, the voxels, the schedule and the store are the same for both;
`buildPolygons`, `TileMesh` and `mesh` are what would change.

Refused: marking each patch with the largest of three or four sizes. A person's search takes three to six times as long,
1% of paths are lost, and every creature is rounded up to one of the sizes.

A patent, US 8,810,566, covers one mesh for many sizes by lines set off from its walls, or arcs round its corners, at
the walker's radius. What was tried uses neither, and whether that is enough is a lawyer's question.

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
nav                    the navigator, its schedule, its threads
debugdraw              flat vertex lists, over tile and mesh
```

| library | may not include |
|---|---|
| `types` | anything but the vector types |
| `tile` | Bullet, ESM, the store, threads |
| `scene` | Recast, the store, `Resource` |
| `store` | `scene`, `mesh` |
| `mesh` | `scene`, `store`, Bullet |
| `nav` | the settings' values, the loading listener, ESM |

About 9,700 lines come to an estimated 6,700. `mwworld/navigatorsettings` reads the settings, and `mwrender` turns the
debug lists into nodes.

### The stages

```cpp
// types/agentbounds.hpp: as today, with CollisionShapeType

// tile/agentvoxels.hpp: all that a tile's polygons depend on in a walker
struct AgentVoxels {
    std::int32_t mRadius;                       // at most the border less 3: a wider one paths at the widest
    std::int32_t mHeight;
    float mSwimDepth;
    auto operator<=>(const AgentVoxels&) const = default;
};
std::optional<AgentVoxels> toVoxels(const AgentBounds& agent, const BuildSettings& settings);

// tile/tilegeometry.hpp
struct TileGeometry {
    std::vector<float> mVertices;               // tile-local, so a tile does not depend on where it lies
    std::vector<std::int32_t> mIndices;
    std::vector<AreaType> mAreas;
    std::vector<WaterPlane> mWater;
    bool mHoldsMoved;                           // then never stored
};

// tile/voxelfield.hpp
class VoxelField;                               // Recast's solid field, its floor on a whole voxel
Result<VoxelField, BuildError> fillVoxels(const TileGeometry&, const BuildSettings&);

// tile/tilemesh.hpp: one block, header and trimmed arrays; what the store writes and Detour's builder reads
struct TileMeshHeader {
    float mMinHeight, mMaxHeight;
    std::uint32_t mVertices, mPolygons, mDetailVertices, mDetailTriangles;
};
class TileMesh {
public:
    static std::optional<TileMesh> parse(Misc::ByteBuffer bytes);       // checks every count and index
    bool isEmpty() const;
private:
    Misc::ByteBuffer mBytes;                    // the only allocation
};

enum class BuildError : std::uint8_t { OutOfMemory, TooManyPolygons, RecastFailed };
Result<TileMesh, BuildError> buildPolygons(const VoxelField&, std::span<const WaterPlane>, const AgentVoxels&,
    const BuildSettings&);
Result<TileBytes, BuildError> makeTileBytes(const TileMesh&, std::span<const Connection>, const AgentVoxels&,
    TilePosition, const BuildSettings&);
```

`Result` is `Misc::Result`.

### The scene

```cpp
// scene/scene.hpp
struct ObjectShape {                            // each keeps the instance that owns it alive
    std::shared_ptr<const btCollisionShape> mGround;
    std::shared_ptr<const btCollisionShape> mAvoid;
};
class Scene {
public:
    class Edit;                                 // holds the lock; every change is a member of it
    Edit edit();
    TileGeometry gather(TilePosition tile) const;
    std::uint32_t getRevision(TilePosition tile) const;
};
```

A change without the lock does not compile, and an object's avoid area is a field of the object, so it moves with it.

### The schedule

```cpp
// tileschedule.hpp: no thread, no clock
enum class TileState : std::uint8_t { Absent, Queued, Reading, Building, Present, Empty };
struct TileSlot {
    TileState mState;
    std::uint32_t mWanted, mHeld;               // revisions; stale where they differ
    TimePoint mDue;
};
struct TileJob { TilePosition mTile; std::uint32_t mRevision; SizeMask mSizes; };

class TileSchedule {
public:
    void post(TilePosition tile, SizeMask sizes, std::uint32_t revision, TimePoint due);
    std::optional<TileJob> take(TilePosition player, TimePoint now);    // the wait's tiles first
    void finish(const TileJob& job, TileOutcome outcome);
    std::size_t countRequired(TilePosition player) const;               // what a wait stands on
    void cancel();
};
```

It holds the tiles round the player in a flat array, at most 41 by 41, a slot a size.

### The store

```cpp
// store/tilestore.hpp
enum class EntryKind : std::uint32_t { Tile, Place, Prepared };
struct PlacedTile {                             // sorted by key; 32 bytes
    ContentStore::Key mKey;
    std::uint32_t mOffset, mBytes;              // equal tiles share one offset
    std::uint64_t mReserved;
};
TileBake bakeTile(const TileGeometry&, std::span<const AgentVoxels>, const BuildSettings&, TileStore&);
```

- `Tile` is one tile, written in play. `Place` is all a bake made of one place, in one file. `Prepared` is the bake's
  own entry, whose payload names each place's file.
- A tile is found by its content in each, so a stale file costs a miss and never a wrong tile.

### The navigator

```cpp
class Navigator {                               // no interface and no stub: one that is off knows no size
public:
    Navigator(const Settings&, TileStore*, Resource::CacheBudget&, const Clock& = steadyClock());
    Scene::Edit edit();
    void update(Scene::Edit& edit, const osg::Vec3f& player);
    bool addAgent(const AgentBounds&);
    void removeAgent(const AgentBounds&);
    Misc::JobProgress awaitRequired(std::chrono::milliseconds patience);
    void awaitAll();
    std::shared_ptr<const NavMesh> getNavMesh(const AgentBounds&) const;
};

// mesh/queries.hpp: a plain vector out, so no Detour header leaves the library
PathStatus findPath(const Navigator&, const AgentBounds&, const PathRequest&, std::vector<osg::Vec3f>& path);
```

## Seeing it

**The overlay is there already.** The console's `tnm` draws the mesh in the ray tracer, by a raster pass after the
upscaler that tests against the trace's own distance. Walls hide it and nothing ghosts. What it needs:

- **Colours that say something**: ground, water, doors and pathgrid links each their own, where ground is white today.
- **Lines two pixels wide, over the fill**, and a faint trace of what a wall hides.
- **Tiles kept on the card.** Today the whole mesh is flattened again each frame.

Refused: the mesh as traced geometry, which the denoiser and the upscaler would blur, and which cannot hold lines. A
second acceleration structure with rays of its own, which needs this pass for the lines all the same.

## Trying it by hand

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
  height a narrower walker's floor holds a wider one's; a path never leaves the mesh; a block parses back to itself.
- **The schedule against a plain model**, over random orders of post, take, finish and cancel.
- **Old against new, over captured cells**, square by square, then by paths. Every difference is given a reason. It goes
  with the old code.
- **A fuzz target for `TileMesh::parse`.**
- **No allocation in a warm build or query**, held by a test. Benchmarks a stage, a query and the block.

## Decisions

- **Stages over plain data, no entity system.** What varies is a tile, and there are at most 1,681 round the player.
- **A place's tiles are one file, and play still writes a tile a file.** Unreal cuts its mesh by place too. Refused:
  one large pack, which must be rewritten or grow; tiles shared across the world, as packing saves the same without an
  index.
- **LZ4 at its high setting for a bake.** zstd saves 19 MiB more on vanilla, and is a second codec for the store.
- **`JobProgress` moves to `components/misc` here**, in batch 3, and not with the bake.
- **Detour keeps 32-bit references.** The busiest tile of vanilla's bake has 140 polygons, and every reference is used
  under the lock that made it.
- **A size too wide for the border paths at the widest that fits.** Today its tiles do not join.
- **The navigator's thread runs at ordinary priority** *(user)*, as the bake's proposal has it.
- **A new library, `components/nav`, takes the place of upstream's folder** *(user)*.
- **The old folder is deleted, and its files that hold behaviour stay off the kept-deleted list**, so an upstream fix
  arrives as a conflict and is carried over by hand. Upstream made 23 changes there in the past year, 9 of
  them to the navigator itself. Refused: a rewrite in place, where a fix can merge cleanly into code whose
  meaning changed.

### Open

1. **A mesh a size, or the bare mesh with widths.** My pick is a mesh a size. The bake knows each room's creatures, so
   a size nobody has met is rare, and the bare mesh pays for it in every search. It is worth another look if its search
   comes within about twice Detour's.
2. **Whether the `nav` verb walks, or only asks.** My pick is both, the asking first.

## Plan

Each batch leaves the build and the tests green. From batch 3 on, `./omw release tour` over a full store and the `nav`
verb's record are compared before and after.

1. **Faults that stand alone**, each with a failing test first: the lock held while a tile is made, the avoid area lost,
   the tile over the limit, the dodge that never changes, the tolerance in the wrong units, the thread's priority.
2. **Eyes**: the overlay's colours and lines, the keys and the walkers, then `nav`'s asking. The rest is judged by them.
3. **Moves and names alone**: `components/nav`, no change of behaviour. No tile's key changes.
4. **The stages**, with their tests, held against the old build over captured cells. The tile's version goes up once,
   here, with the block.
5. **The scene and the schedule**: `Edit`, one record a tile, a job for all sizes. The old containers go.
6. **The store**: `Place` entries.
7. **`nav`'s walks**, then the bake, by its own proposal.

When it lands, `docs/navigator.md` takes the decisions.
