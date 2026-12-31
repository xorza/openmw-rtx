# Proposal: the navigation mesh as a resource, its build made cheaper, and benches that show it

The game already has the resource system this asks for, and every model and texture goes through it. The navigation mesh
goes half through: it shares the memory budget and keeps a cache of its own beside the shared one. This makes it one
more kind in the shared cache, and puts the preparation on the shared batch runner.

The build's threads are already 99.7% busy, so time comes only from cheaper tiles. The first two savings are defects:
one empty seabed is built 22,000 times, and all land has water to swim in underneath. The benches come first, as today's
build a tile the game does not have. Measurements: `docs/research/2026-12-31-what-a-navigators-tile-costs.md`.

*(user)* marks what the user decided.

## What is wrong

- **Two caches do one job.** `NavMeshTilesCache` has its own list, map, eviction and figures, 176 lines that repeat
  `Resource::BudgetedObjectCache`. The rule "least recently used goes first" is written twice.
- **The unit on disk is not the unit in memory.** A place is one file. Reading it copies some 90 tiles one by one into
  the cache, where each is found, aged and evicted alone. An evicted tile brings its whole place back from disk.
- **Equal ground is not one tile.** `docs/navigator.md` promises it. A tile's box is rounded in world coordinates before
  it is moved to the tile's corner, so the same flat ground gets another key in nearly every tile.
- **The preparation has a thread pool of its own**, the same as `Rtx::Job` and `Rtx::runInParallel` do: a next index, a
  count, a wait with patience, a stop. Its threads and the navigator's have no names, against `docs/architecture.md`,
  "Threads".
- **Water lies under all land.** A tile of hills has a second mesh below it, 42% of its build, and no path leads there.
  Land has no gap, so between the open sea and that sheet always lies a strip too low for the walker, which Recast
  leaves out. Built at three slopes up to a cliff, the sea and the sheet were two separate meshes each time.

The caches are no speed problem in play: copying a tile takes under a microsecond.

## The resource, final form

A texture, a model and a navigation tile then live the same way:

| | on disk | in memory, under the one budget | in use |
|---|---|---|---|
| model | the game's files | `BudgetedObjectCache`, shared template | an instance in the scene |
| texture | the content store | `BudgetedObjectCache`, shared image | levels on the card |
| navigation | `TileStore`, a file a place | `BudgetedObjectCache`, shared `TilePack` | Detour's tile in `NavMesh` |

```cpp
// components/nav/store/tilepack.hpp
/// Tiles read and kept as one: a place's, or the one tile that play built. None for a place whose file went, so that
/// its other tiles do not ask the disk again.
class TilePack {
public:
    TilePack() = default;

    /// `tiles` in any order, each key once.
    explicit TilePack(std::vector<StoredTile> tiles);

    /// Null where the pack has no such tile.
    const TileMesh* find(const ContentStore::Key& tile) const;

    /// What it takes of the heap, for the budget.
    std::uint64_t getHeldBytes() const;

private:
    std::vector<StoredTile> mTiles; // by key
};

// components/nav/store/tilecache.hpp, in place of navmeshtilescache.{hpp,cpp} and its stats
struct TileCacheStats {
    Resource::CacheStats mPacks;

    /// Tiles asked for, those that needed no build, and those play built and kept.
    std::size_t mAsked = 0;
    std::size_t mFound = 0;
    std::size_t mBuilt = 0;
};

/// The packs read or built of late, over the store they come from. Any thread's.
class TileCache {
public:
    /// @param store null for nowhere. Both outlive this.
    TileCache(TileStore* store, Resource::CacheBudget& budget);

    /// The tile, which keeps the pack it lies in, from memory or else the disk. Null where it must be built.
    std::shared_ptr<const TileMesh> find(const ContentStore::Key& tile);

    /// Keeps a tile that play built, and files it.
    void keep(const ContentStore::Key& tile, TileMesh mesh);

    TileCacheStats getStats() const;

private:
    TileStore* const mStore;
    Resource::BudgetedObjectCache<ContentStore::Key, std::shared_ptr<const TilePack>> mPacks;
    std::atomic<std::size_t> mAsked = 0;
    std::atomic<std::size_t> mFound = 0;
    std::atomic<std::size_t> mBuilt = 0;
};

// components/nav/store/tilestore.hpp
class TileStore {
    /// The place that has `tile`, or nothing for one the index does not name.
    std::optional<ContentStore::Key> findPlace(const ContentStore::Key& tile) const;

    /// Empty where the file went or does not read.
    TilePack readPlace(const ContentStore::Key& place);

    /// A tile of play's own.
    std::optional<TileMesh> readTile(const ContentStore::Key& tile);
    // the rest as it is; `read(key, found)` goes
};

// components/resource/budgetedobjectcache.hpp
explicit BudgetedObjectCache(CacheBudget& budget, EvictionTurn turn = EvictionTurn::ByUse);

// components/contentstore/key.hpp: `KeyHash` becomes the standard's
template <> struct std::hash<ContentStore::Key>;
```

A tile in play, before and after:

```cpp
// before: a copy out of the cache, or a whole place read and copied in, tile by tile
if (mCache.get(key, mesh)) { … }
if (const TileMesh* stored = mStore->read(key, work.mStored)) {
    makeTile(target, *stored, work);
    for (const StoredTile& kept : work.mStored) mCache.set(kept.mKey, kept.mMesh);
}

// after
if (isKept) { // a tile that holds what moved is one moment's: it asks for nothing and leaves nothing
    if (const std::shared_ptr<const TileMesh> mesh = mTiles.find(key)) {
        makeTile(target, *mesh, work);
        continue;
    }
}
```

Who owns what, and who calls whom:

```
World ── TileStore ── index: tile → place
  └─ Navigator
       ├─ TileCache ──→ TileStore
       │    └─ BudgetedObjectCache<Key, shared TilePack> ──→ CacheBudget
       └─ NavMesh, one a size ── Detour's tiles, a copy each

Navigator::makeTile ─→ TileCache::find ─→ TileStore::findPlace, and the place's pack: getOrLoad ─→ TileStore::readPlace
                    │                  └→ else the tile's own pack, or TileStore::readTile
                    ├→ fillVoxels, buildPolygons            where that found nothing
                    ├→ makeTileBytes ─→ NavMesh::put
                    └→ TileCache::keep ─→ TileStore::write   after the mesh has it
```

- **The place is the unit in memory**, as it is on disk. Unreal's [world
  partition](https://dev.epicgames.com/documentation/en-us/unreal-engine/world-partitioned-navigation-mesh) loads and
  unloads its mesh by chunks too. The cost: one tile in use keeps its place's 155 KB, and a tile two places share is
  held twice.
- **A pack is shared and never changes**, so nothing is copied under a lock. This replaces "A navigator's tile is copied
  out of its cache" in `docs/memory.md`, whose reason was that a mesh held an item for each tile. No mesh holds a pack:
  it is let go once Detour has its bytes.
- **Detour's tile stays the mesh's own copy.** Detour writes links and positions into it, so it is an instance, as a
  model in the scene is. It is dropped when the player leaves its area. The area bounds it at 1,009 tiles a size, 2 to
  4 MB, so the budget does not count it.
- **Navigation still goes first when memory runs short**, being a read away. That is the constructor's new argument,
  which every other cache leaves as it is.
- **A failed build leaves no entry.** The tile is built before `keep`, so the shared cache needs no notion of a load
  that found nothing.
- **The tile is what `find` returns, not the pack**, by the shared pointer's
  [aliasing constructor](https://en.cppreference.com/w/cpp/memory/shared_ptr/shared_ptr). So a pack without the tile
  asked for is no case a caller can meet.
- **`Nav::Stats::mCache` becomes `TileCacheStats`** and takes the three store counters with it. The `NavMesh` rows of
  the F3 screen and the harness's report then count packs in memory, and tiles asked, found and built.
- **`TileCache` is no resource manager.** `GenericResourceManager` brings a file system, an expiry time and OpenGL
  release, none of which a tile has. `ImageManager::mHeaders` uses the cache by itself in the same way.
- **The next kind of asset does the same**: a key, a shared constant value, the bytes it holds, and a turn. Refused: a
  new asset framework over models, textures and navigation. The cache is already that, and what differs, how each is
  read and mounted, would stay different under it.
- **No loading ahead by cell.** The longest wait in a whole tour is 12 ms.

## The workers, final form

`Job` and `runInParallel` move, with their tests, from `components/rtx/threads` to `components/misc`, beside the
`JobProgress` that `Job` answers with: the game may not name the ray tracer for them. Refused: a library of its own, for
two headers without a source. `Hands` gains one case:

```cpp
enum class Hands : std::uint8_t {
    Every,
    AllButOne, // the main thread draws the loading screen
    Half,
};
```

`NavMeshPreparation` keeps `await` and `finish`, and loses its threads, mutex, condition variable, counters and
`Setup::mHands`. `Setup` gains the places to build, `std::vector<NavMeshPlace> mPlaces`, which the harness thins:

```cpp
mJob.start("navmesh", count, [this](const std::stop_token& stop, Misc::Job& job) {
    Misc::runInParallel(
        "navmesh", mPlaces.size(), Misc::Hands::AllButOne, stop, [] { return 0; },
        [&](const std::size_t at) {
            bakeOrWarn(at, stop); // a place that throws is told of and left to play, as now
            job.advance();
        }
    );
});
```

- **A world with no places starts no job**, as a job has a step at least, and `await` then waits for the disk alone.
- **Play keeps the navigator's own thread**, started through `Platform::startThread` as "navigator". It takes the tile
  the player waits for first and changes its mind as they move. The shared `WorkQueue` is first in, first out, and a
  tile behind a preload would hold up a frame.
- **Refused: one pool for the whole game.** The loading screen's batches never overlap each other or play, so a pool
  would save thread starts alone.
- **It makes nothing faster.** It removes a second route to one result, and names the threads in a profile and a crash
  report.

## The build made cheaper

Shares are of the preparation's CPU time. All savings are estimates; only the shares are measured.

| | touches | saves | output |
|---|---|---|---|
| 1. One box for every tile | our code | 10% | the same mesh, new keys |
| 2. No water under land | our code | about 15% | that sheet goes |
| 3. Two open changes to Recast | Recast | 15 to 20% of the rest | the same, by their author's checks |
| 4. Copy the ground straight, not span by span | our code | about 5% of the rest | the same |
| 5. Heights inside polygons, worked out once | Recast | up to 5% of the rest | the same |

Together they would bring 125 s to about 75 s on 15 threads, and the handheld's 527 s to about 315 s.

**1. One box for every tile.** The box is made from the tile's corner, where it is the same everywhere:

```cpp
// before: rounded where the tile lies, then moved
const TileBounds bounds = makeRealTileBoundsWithBorder(mSettings, tile);   // world floats
at(x) = static_cast<float>(x - corner.x());

// after: one constant box; land and water are moved to the corner in doubles, then cut to it
const TileBounds box = makeTileBoxWithBorder(mSettings);                    // [-108.8, 979.2]
```

The sea's tiles in one place are then one, by the comparison `bakePlace` already makes, and the store holds some 20,000
fewer.

**2. No water under land.** Morrowind's land has no holes, so what lies under it is solid. The voxel field notes how
high the land reaches in each column, and a column gets no water below that:

```
before   land ▬▬▬▬▬▬▬        after   land ▬▬▬▬▬▬▬
              (air)                       (solid)
         water ≈≈≈≈≈≈≈
```

Under a bridge, a pier or a floor the water stays, as those are objects:

```cpp
// setGround tells land from objects, and TileGeometry keeps how many of its triangles, the first ones, are land
void setGround(TileGeometry& geometry, std::vector<GroundTriangle>& land, std::vector<GroundTriangle>& objects);

class VoxelField {
    /// The lowest voxel of the land in each column, or none: noted once the land is in and the objects are not.
    std::vector<std::uint16_t> mLandFloors;
};
```

The notes serve every size, each with its own swimming depth. The digest of a tile's ground takes the count in.

- Refused: land voxels that reach down to the field's bottom and swallow the water. Recast keeps the higher area where
  two spans join, and water's is above that of ground too steep to walk, so a hillside would turn to water.
- Refused: leaving the water out of a tile whose land is all above it. It is simpler and keeps the pockets under shores.

**3. Recast's two open changes.** [#5](https://github.com/OpenMW/recastnavigation/pull/5) batches the rasterizer's spans
and speeds up the ledge filter. [#6](https://github.com/OpenMW/recastnavigation/pull/6) keeps each span's neighbours,
for 16 bytes a span while a tile is built. Both start at the very commit pinned here and touch different files. Their
author reports 574,259 tiles equal and a whole bake 1.33 times faster, other changes included
([#9285](https://gitlab.com/OpenMW/openmw/-/issues/9285)). They are unmerged, so they need a review of our own. The
ledge filter's gain was shown on columns of 24 spans. Ours should be far shorter, which was not counted, so that part
may come to little. Its batches start on an empty field alone, so after item 2 they serve the land and not the objects.

**4. Copy the ground straight.** `addGroundAndWater` puts every span back through `rcAddSpan`, which walks the column
from its bottom, once a size. The spans are already sorted and apart, so they can be linked in order. A column whose
heights are clamped at the field's top takes today's path.

**5. Heights inside polygons.** For every point it adds, Recast measures each sample against every triangle again.
Keeping each sample's error and measuring only against new triangles gives the same result, as in
[Garland and Heckbert](https://www.mgarland.org/files/papers/scape.pdf), section 4. It comes last, on top of #6, and
only if the stage still shows.

Looked at and refused:

- **A border that shrinks with the walker.** A person needs 10 voxels where all tiles have 16, which is 14% fewer
  columns. But sizes would no longer share their voxels, and the mesh would change near every tile's edge. To be
  measured again after items 1 to 4.
- **Stopping early where nothing is left to walk on**: 0.3%.
- **One tile shared between places**: at most 4%, for a pack that needs a second file to be whole, or tiles lost when a
  start is stopped.
- **Longest place first**: all threads end within 0.4 s of each other.
- **A faster way to cut regions** (monotone or layers): Recast's own demo says it gives long thin polygons and detours.

## The benches, final form

What is wrong with today's three:

- **The tile they build is not one of the game's.** It has 305 polygons, where the largest of vanilla's 232,620 has 170
  and the median 6. It builds faster than the median one, so its stages weigh differently too.
- **`gather` times a test's helper**, `VoxelScene::gather`. Nothing times `Scene::gather`, reading a place, or the whole
  preparation, whose time is one line in a log.
- **A path is asked of 21 tiles**, where play holds up to 1,009. Rays and random points are not timed.
- **The cache's bench keeps empty meshes**, in twelve cases that differ by size alone.
- **No command runs them.** One is built with `ninja` by hand, and a bench that was renamed stays in the build folder
  and runs as if it were current. That happened during this very investigation. The queries' bench is missing from the
  smoke run.
- **Every real question needed a trial edit.** Three of the measurements in `docs/research/` came from traces that were
  written, used once and thrown away.

Three levels then, each for one question:

| | answers | workload | takes |
|---|---|---|---|
| `omw release micro nav` | is it faster, and its output the same? | made scenes, or the content's tiles | seconds |
| `omw release nav --build` | how long does a player wait? | every place, or one in N | 16 s at one in 8 |
| `omw release nav` | how long does a question take in play? | the content's pathgrids | as now |

### `micro nav`: one function

One binary, `openmw_nav_benchmark`, in place of three:

```
apps/benchmarks/nav/
  workload.{hpp,cpp}   the made scenes, and the corpus where one is named
  tilebuild.cpp        digest, voxels, polygons, Detour's bytes, for each workload
  scene.cpp            Scene::gather, and an edit, in a town's cell
  store.cpp            TilePack: packed, read, a tile found
  queries.cpp          path in reach and out of it, nearest, ray, random point, over 1,009 tiles
```

The made scenes are the kinds that hold the time, each with the triangles and polygons its kind has by the median:

| scene | triangles | polygons | stands for |
|---|---|---|---|
| hills over water | 237 | 11 | 34% |
| shore | 349 | 20 | 26% |
| ground under water | 180 | 2 | 24% |
| room, dry | 407 | 8 | 3% |
| crowded, the p99 | 2,100 | 58 | the longest waits |

**The corpus is the content's own tiles**, taken from the player's files and never committed, as
`openmw_rtx_chain_encode_benchmark` already takes textures:

```
./omw release nav --tiles=out/tiles.bin --every=400     # some 450 grounds of vanilla
OPENMW_NAV_BENCH_TILES=out/tiles.bin ./omw release micro nav --out=before.json
…edit…
OPENMW_NAV_BENCH_TILES=out/tiles.bin ./omw release micro nav --against=before.json

tiles/polygons       6.71 → 5.52 ms a mesh   -17.7%   spread 0.6%   output the same      (made-up figures)
```

- **The label carries a digest of the corpus and of every byte built from it.** A change that moves a tile shows in the
  line that shows its time. This is what items 3 to 5 are held to.
- **One tile in N by its key**, so a kind has the weight it has in the world, and one command picks the same tiles
  twice. A mean over the corpus then foretells the preparation. Refused: tiles picked by hand, which is how today's
  scene came about.
- **A corpus is taken anew once batches 5 and 6 are in**, as both change what a tile is made from.
- **Each build bench runs on one thread and on all.** The preparation keeps both threads of a core busy, where a gain
  from fewer mispredicted branches shrank from 15.9% to 3.9% (`docs/research/2026-11-13-preparation-cpu-by-codec.md`).
- **`micro` builds what it runs**, so no stale binary answers, and refuses any flavour but `release`. It repeats each
  bench in
  [random order](https://github.com/google/benchmark/blob/main/docs/random_interleaving.md) and compares medians beside
  their spread, as `bench --ab` does. Refused: Google Benchmark's `compare.py`, which needs numpy and scipy.
- **A bench is declared by one CMake call, which registers its smoke run too**, so none is forgotten. CTest goes on
  running each once and judges no time.

### `nav --build`: the whole wait

It stands the game up without a store, then runs a `NavMeshPreparation` of its own into an empty one, with the main
thread asleep. It writes a record as `bench` does: wall and CPU time, threads, meshes, bytes, the p50, p99 and longest
place of each kind, and a digest of the store. `omw record --against` reads two of them, and refuses two that differ in
content, threads or `--every`.

- **`--every=8` does one place in eight**, in an estimated 16 s. Unless named it does all, and that is the figure to
  quote.
- **`--cpus=N`, or `all`, shows how it scales.** The process keeps to that many logical CPUs before any thread starts,
  as the harness already keeps to the performance cores, and the preparation counts what it may use. So the game needs
  no thread count from outside.
- **It prints the mix of kinds it met**, in the table above. A content that drifts from the made scenes shows there.

### `nav`: questions in play

It already asks thousands of real questions, and now times each: mean, p99 and longest, a line a size, in the record.
Beside each edge it asks the two nodes of a cell that lie farthest apart, as `--walkers` already picks them, since the
edges alone are short.

### What it takes in the code

```cpp
// components/nav/navigator/bakeplace.hpp: one function becomes two, and `Ground` comes out of its source
std::optional<std::vector<Ground>> gatherPlace(
    const Scene&, const TileRange&, const BuildSettings&, const std::stop_token&);
std::optional<StoredPlace> bakePlace(
    std::span<const Ground>, std::span<const AgentVoxels>, const BuildSettings&, TileStore&, const std::stop_token&);

// components/nav/corpus/tilecorpus.hpp: what `--tiles` writes and the bench reads, a library the game does not link
struct CorpusTile {
    TileGeometry mGeometry;
    std::vector<AgentVoxels> mSizes;
};
void writeCorpus(const std::filesystem::path&, std::span<const CorpusTile>);
Result<std::vector<CorpusTile>, CorpusError> readCorpus(const std::filesystem::path&);

// apps/openmw/mwworld/navmeshplaceloader.hpp: out of NavMeshPreparation, which keeps the threads and the count
struct LoadedPlace {
    std::list<LoadedCell> mCells; // ahead of the scene, which views their land
    Nav::Scene mScene;
    Nav::TileRange mTiles;
    std::vector<Nav::AgentVoxels> mSizes;
};

class NavMeshPlaceLoader {
    /// The place as the game loads it, or null where `stop` was asked for. Any thread's.
    std::unique_ptr<const LoadedPlace> load(const NavMeshPlace& place, const std::stop_token& stop);
};
```

```
NavMeshPreparation ─→ NavMeshPlaceLoader ─→ gatherPlace ─→ bakePlace ─→ TileStore     the game, `nav --build`
nav --tiles        ─→ NavMeshPlaceLoader ─→ gatherPlace ─→ writeCorpus
micro nav          ─→ readCorpus ─→ fillVoxels, buildPolygons, makeTileBytes
```

The bench then builds what the game builds, by the game's own path to it. Refused: timers inside `buildPolygons` for
each of Recast's stages. `omw profile` already tells them apart by function, with nothing left in the game.

## Decisions

**The water under land goes.** No path leads there from the open sea or from land, so none is lost. The one way in is at
the rim of the content, where a cell of land meets one without any, and a path through solid land is wrong there too.
The cost is content that puts a place to be reached under its land in an outdoor cell. I know of none, and
`nav --against` tells for each content it is run on.

**The batch runner moves to `components/misc`, not to a library of its own.** It is two headers over what
`components/misc` and `components/platform` hold already.

**The place is what the cache holds, and the tile is what it answers with.** One read brings all that is asked next, and
no caller sees a pack without its tile.

**Recast's sources live in the tree** *(user)*, `Recast`, `Detour` and `DebugUtils` under `extern/recastnavigation`,
some 23,000 lines, with a note of the commit they are from and of what we changed.
[Godot](https://github.com/godotengine/godot/tree/master/thirdparty) keeps its Recast the same way. So a change to
Recast is a commit here, reviewed and tested with the code that needs it, and nothing is fetched. The cost is that a
later change of OpenMW's is merged by hand. Refused: a fork of ours, a second repository to keep in step; patches put on
at the fetch, 1,900 lines that no compiler checks until then.

**Three of upstream's files change** *(user)*, a few lines each. `components/CMakeLists.txt` names the two headers,
`extern/CMakeLists.txt` the folder of Recast, and `components/resource/stats.cpp` the new `NavMesh` rows.

## Plan

Each batch leaves the tests green and is a commit, 8 three. Batches 8, 9 and 11 record their lines in `UPSTREAM.md`.

1. **`NavMeshPlaceLoader`, `gatherPlace`, `bakePlace` and `Setup::mPlaces`**, code moved with no change in what it does.
2. **The corpus and `nav --tiles`.** Tests: a corpus read back is what was written; a file cut short is refused; one in
   N by key picks the same tiles twice.
3. **`openmw_nav_benchmark` and `omw micro`**; the three old benches go. Tests, of the driver: a debug flavour is
   refused; two runs of unlike corpora are refused; medians and spread worked out by hand.
4. **`nav --build` and the timed questions.** Tests: the record's figures from hand-made places. Then the baseline of
   all that follows, in `docs/research/`: laptop and handheld, one thread and all.
5. **One box for every tile.** `makeTileBoxWithBorder`, land and water cut in the tile's own coordinates. Tests: a flat
   tile near the middle and one 200,000 units out have one key; so do two under water; a cell's edge that crosses a tile
   still cuts it.
6. **No water under land.** Tests: hills over water have ground alone, a slope too steep to walk over water has
   nothing, a bridge has both, and a shore keeps the open water and the ground it has now.
   `waterFarUnderAFloorLeavesTheFloorAsItIs` stays, as a floor is no land. `nav --against` a run from before.
7. **The ground's copy.** Tests: columns of none, one and many spans, water between two, and the clamp at the top, each
   equal to what `rcAddSpan` gives.
8. **Recast's sources to `extern/`**, verbatim at the commit pinned now, and the fetch goes. Then a commit for each of
   the two changes, reviewed, with its author named. After each the corpus's output must be the same, and at the end a
   whole store's.
9. **The move of `Job` and `runInParallel`** to `components/misc`, verbatim.
10. **The preparation on them**, with `Hands::AllButOne`, and the navigator's thread named. Tests: a place that throws
    leaves the others done; a stop returns and the next start goes on; no places are done at once.
11. **`TilePack`, `TileCache` and the cache's two changes**; `NavMeshTilesCache` and its tests go, and the bench's
    `store.cpp` comes. Tests: a second tile of a place reads no file; navigation goes before a model used earlier; a
    rotted place is read once and falls back to the tile's own file; a tile that holds what moved asks for nothing; a
    failed build leaves nothing.
12. **Heights inside polygons**, if the stage still takes over 5%.
13. **The documents**: `docs/memory.md`, `docs/navigator.md`, `docs/architecture.md`, `docs/harness.md`, `AGENTS.md`,
    and this file deleted.

Batches 5 and 6 come before the first release that has the preparation, and raise `TileStore::sVersion` once between
them. A player who had prepared the world would wait through it again. Batches 7, 8 and 12 must not raise it.
