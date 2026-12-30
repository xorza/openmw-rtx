# The navigator

*(user)* marks a decision the user made.

Its tiles, and the updater that makes them. The figures are in `research/2026-12-05-what-moves-under-the-navigator.md`,
`research/2026-12-05-a-crossing-waits-behind-tiles-built-again.md` and
`research/2026-12-05-what-a-wait-for-the-navigator-holds.md`.

- **The navigator's tiles in the content store** *(user)* (`DetourNavigator::NavMeshTileStore`): a tile is keyed by
  everything Recast builds it from, by value (`research/2026-11-10-navmesh-cache.md`). Refused: SQLite; a key of model
  paths and transforms.
- **The navigator's mesh holds an object where it last rested** *(user)* (`TileCachedRecastMeshManager::settle`): built
  at each moment, a tile under a floating scrap was built several times a second. The cost: what travels and never rests
  stays where it last did. Refused: out of the mesh while it moves, as Unity has it, which is right where agents steer
  round what moves, and nothing here does; a kept heightfield, for the smaller part of a build.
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
  (`MWWorld::CellRef::isPlacedAsMade`), as Bethesda's later engines keep a flag an aspect
  ([CommonLibSSE](https://github.com/Ryan-rsm-McKenzie/CommonLibSSE/blob/master/include/RE/T/TESObjectREFR.h)). Refused:
  the content's pose kept on every reference; the save's own rule of what changed, which marks a sixth of a new game's
  objects.
- **The running game goes on writing the navigator's tiles** *(user)*. Refused: a store written only by a bake before
  play, which costs every tile of every agent size up front.
- **The navigator's worker serves what a wait stands on first** *(user)* (`SpatialJobQueue::popAbsentCloserThan`).
  Refused: the mesh's absent tiles first by the straight line, which is not the wait's distance; upstream's draft
  [!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517), which orders nothing until a wait has begun; and,
  measured, a second worker and the waiting frame running its tiles' jobs itself.
- **A navigator job posted while its tile's job is at work is held until that one ends** (`JobQueue::hold`). Refused:
  upstream's queue of it, where the worker found the tile locked and put it off by an interval, idle, with a frame
  waiting.
- **A navigator's mesh is asked whether it holds a tile, and nothing beside it keeps count** *(user)*
  (`Job::mAbsentTile`). Refused: upstream's set of present tiles, kept by hand, under which waits passed tiles no mesh
  held; that set mended, as upstream mended it once more
  ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598)), which leaves the copy for the next path to miss.
- **A wait takes the navigator jobs it stands on out of their delay** *(user)* (`JobQueue::flush`), as the kernel's
  `flush_delayed_work` does ([kernel.org](https://docs.kernel.org/core-api/workqueue.html)). Refused: no delay for any
  tile the mesh lacks, which leaves one changed every frame built every frame.
- **A navigator job is of a mesh's tile** *(user)* (`DetourNavigator::MeshTile`). Refused: upstream's key of agent and
  tile, under which a post for an agent's new mesh was dropped behind a queued job of the mesh before; the manager
  cancelling a mesh's jobs, a call every such place must remember.
- **The navigator's delayed jobs are a heap by the time each is due** *(user)* (`JobQueue::mDelayed`), as Java's
  `DelayQueue`.
- **The navigator's thread is not lowered** *(user)*. With every core busy and every tile stored, no frame waited for a
  tile. On a handheld a flight's median frame grew by 0.6 to 0.9 ms, as more tiles are built while it flies. Refused:
  below normal, which cost the handheld the same and fell behind where tiles were missing. Refused: raising the thread
  while a frame waits, which Linux does not let a thread in the idle class do.
- **The path's tolerance is read in the game's units**, as the Lua reference and the callers in pursuit and combat mean
  it. Refused: the mesh's units, where a script's 1 was 34.
