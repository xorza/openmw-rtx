# The navigator

*(user)* marks a decision the user made.

The scene it is built from, its tiles, and the schedule that asks for them. The figures are in
`research/2026-12-05-what-moves-under-the-navigator.md`,
`research/2026-12-05-a-crossing-waits-behind-tiles-built-again.md`,
`research/2026-12-05-what-a-wait-for-the-navigator-holds.md` and `research/2026-12-31-islands-on-land.md`.

```
types        what the settings, the AI and Lua name; below openmw-components
  ↑
tile         one tile, from plain values to the bytes Detour takes: Recast
  ↑    ↑    ↑
scene store mesh       physics' shapes │ memory and disk │ Detour's queries
  ↑    ↑    ↑
navigator              the schedule, the threads, and what they keep in step
debugdraw              the mesh and its ground as an overlay draws them
```

- **Each folder is a library, and knows one of the engines it stands on**, so a tile is built and tested with no
  physics, and a scene with no Recast. `RtxSourceTreeTest` holds it.
- **The navigator's tiles in the content store** *(user)* (`Nav::TileStore`): a tile is keyed by
  everything Recast builds it from, by value (`research/2026-11-10-navmesh-cache.md`). Refused: SQLite; a key of model
  paths and transforms.
- **The navigator's mesh holds an object where it last rested** *(user)* (`Nav::SceneEdit::settle`): built
  at each moment, a tile under a floating scrap was built several times a second. The cost: what travels and never rests
  stays where it last did. Refused: out of the mesh while it moves, as Unity has it, which is right where agents steer
  round what moves, and nothing here does; a kept heightfield, for the smaller part of a build.
- **Water a script moves rests as an object does** (`Nav::SceneEdit::moveWater`), as a script drains a room a little
  each frame. Its tiles are kept across sessions: the level it is left at is the same for everyone who plays on.
- **A rest is `min update interval` of the world's own time.** Refused: a wall clock, which takes a pause for a rest and
  makes two runs differ; one step untold, which a script on a timer defeats.
- **A tile is built from what the scene holds** (`Nav::ShapePart`), so a build made for another reason takes no pose in
  mid-motion, and no thread reads a shape physics is moving.
- **A change to the scene is a member of the lock it is made under** (`Nav::SceneEdit`), so one made without it does not
  compile. Refused: upstream's guard, an optional argument every call could leave out. An edit opened inside another is
  part of it, as loading a cell runs the game's own code, and a creature list places its creature there.
- **Each tile's ground is gathered anew.** Refused: upstream's kept triangles a tile, which went stale where a change
  came as they were being made.
- **Land is cut along the diagonals physics cuts it along** (`collectTriangles`), so a path and the feet that walk it
  are on one ground. Half of all squares differed before.
- **Water without bounds is wherever there is ground**, on every side of the world's middle. As a cell of the largest
  size it covered the quarter where both coordinates are above nought.
- **A tile that holds what moved is never kept** *(user)* (`Nav::TileGeometry::mHoldsMoved`), as Unreal keeps a baked
  mesh and applies what moves at run time. Refused: a cap on the store, which still writes them
  (`research/2026-12-05-the-navigators-tiles-over-eight-flights.md`).
- **Every other tile is kept, one that changed after it was first made too** *(user)*. Refused: upstream's rule for its
  database: a tile at a cell's edge is changed by the cells arriving beside it at every crossing, and was built from
  nothing each time.
- **A navigator tile with no mesh is kept as one** *(user)* (`Nav::TileMesh::isEmpty`), and a build that failed is
  not. Refused: writing whatever came back empty, which keeps one failed build for every session after; telling the two
  apart by Recast's error log, which some failed allocations do not write.
- **The game says at the add whether an object stands where the content placed it** *(user)*
  (`Nav::ObjectPlacement`): a cell entered again adds an object where a script left it, which the navigator
  cannot tell. Refused: a tile's first write held until it has stood a while; every object whose record names a script,
  which misses what another object's script moves.
- **A cell reference says whether its pose and scale are the ones it was made with** *(user)*
  (`MWWorld::CellRef::isPlacedAsMade`), as Bethesda's later engines keep a flag an aspect
  ([CommonLibSSE](https://github.com/Ryan-rsm-McKenzie/CommonLibSSE/blob/master/include/RE/T/TESObjectREFR.h)). Refused:
  the content's pose kept on every reference; the save's own rule of what changed, which marks a sixth of a new game's
  objects.
- **What a cell puts into the mesh is told in one place** (`mwworld/navigatorcontent`,
  `MWPhysics::loadObjectCollision`), which knows no loaded cell. The retired tool had a reading of its own, and filed a
  flooded room's water where the game never asked for it.
- **The world's tiles are built on the first start's loading screen** *(user)* (`MWWorld::NavMeshPreparation`), after
  the content, so play reads what it would have built. Vanilla takes two minutes on fifteen threads and 240 MB, and two
  seconds where all of it stands. Refused: a tool and a button for it, a second route with a reading of its own.
- **The whole world is built** *(user)*. Refused: rooms and the ground around arrivals alone, which leaves the open
  country to be built as it is crossed.
- **A creature's size is built where the creature is** *(user)* (`MWWorld::collectAgentSizes`), placed there or brought
  by a list at any level, as entering a room waits for every size in it. Refused: every size in every room, nearly all
  for tiles never asked; a person's size alone, which leaves those rooms waiting.
- **A place is loaded as the game loads it**: a room by itself, and an outdoor cell with the eight about it, of which
  the tiles centred in the middle one are kept. Refused: the whole land in one mesh, which makes other tiles near a
  cell's edge and holds every shape of the world at once.
- **A thread does a place from end to end**, so what is held is at most a place a thread. Refused: one thread that
  gathers for the rest, which needs a queue and a bound for it.
- **Cells are read through the game's `CellStore`**, so moved and deleted references follow the game's reading. A cell
  of a later game is left to play, as loading one registers its objects with the world.
- **A place's tiles are one file, and what play builds a file a tile.** The first tile asked of a place brings the rest
  into memory. A place's file is written and read ten times faster than its tiles apart, and takes a sixth of the disk
  (`research/2026-12-30-one-navmesh-or-several.md`). Refused: one large pack, which must be rewritten or grow; LZ4's
  high setting, 18 times slower to save a tenth.
- **A place is named by its tiles' keys.** After a content change every place is gathered again, and only those that
  changed are built. Refused: a record a place of what it was made from, since one plugin can change any record.
- **An index in memory finds a tile's place, and stands for "prepared"** (`Nav::TileStore::readIndex`). It is written
  last, under a key of the settings and of the stamps of the content files and models
  (`MWWorld::makeNavMeshContentKey`). A stamp that lies costs a build and never gives a wrong tile. Refused: asking by
  the cell a tile lies in, which carries the cell through the scene, the job and the store.
- **The running game goes on writing the navigator's tiles** *(user)*: those a script changed, those of a creature a
  script brought, and those at the edge of the loaded cells. Refused: building each of these up front, at every size.
- **The navigator's worker serves what a wait stands on first** *(user)* (`Nav::TileSchedule::take`).
  Refused: the mesh's absent tiles first by the straight line, which is not the wait's distance; upstream's draft
  [!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517), which orders nothing until a wait has begun; and,
  measured, a second worker and the waiting frame running its tiles' jobs itself.
- **A navigator job posted while its tile's job is at work waits for that one to end** (`Nav::TileSchedule`). Refused:
  upstream's queue of it, where the worker found the tile locked and put it off by an interval, idle, with a frame
  waiting.
- **A navigator's mesh is asked whether it holds a tile, and nothing beside it keeps count** *(user)*
  (`Nav::NavMesh::getState`). It tells a tile with nothing to walk on from one it was never given, and a wait stands on
  either where it has changed: ground may have come to it. Refused: upstream's set of present tiles, kept by hand, under
  which waits passed tiles no mesh held; that set mended, as upstream mended it once more
  ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598)), which leaves the copy for the next path to miss.
- **A wait takes the navigator jobs it stands on out of their delay** *(user)* (`Nav::TileSchedule::expedite`), as the
  kernel's `flush_delayed_work` does ([kernel.org](https://docs.kernel.org/core-api/workqueue.html)). Refused: no delay
  for any tile the mesh lacks, which leaves one changed every frame built every frame.
- **A navigator job is of an area's tile, for every size at once**, so its ground is gathered and voxelized once. A job
  taken before the player left for another worldspace ends as nothing. Refused: a job a size, which voxelized one ground
  for each.
- **What waits is one flat array, a slot a tile round the player** (`Nav::TileWindow`). A look for the next job reads
  1,369 slots, beside a build of milliseconds. Refused: upstream's three queues and their keys, which each had to be
  kept in step.
- **The mesh covers the widest circle of whole tiles it has room for** (`Nav::TileReach`), 1,009 of 1,024. Upstream's
  circle held 1,033, and Detour refused the last nine.
- **The worker reads a stored tile itself**, as a read costs less than the build it saves. Refused: a thread for the
  reads, which gave each job a second state.
- **The navigator's thread is not lowered** *(user)*. With every core busy and every tile stored, no frame waited for a
  tile. On a handheld a flight's median frame grew by 0.6 to 0.9 ms, as more tiles are built while it flies. Refused:
  below normal, which cost the handheld the same and fell behind where tiles were missing. Refused: raising the thread
  while a frame waits, which Linux does not let a thread in the idle class do.
- **Each polygon knows its island** (`Nav::Islands`): all that a walker gets to from it. A goal on another is known
  without a search, which used to look at everything in reach before it gave up. An island may claim too much and never
  too little, so a link one way counts as both.
- **Islands are kept as groups a tile, joined across tiles**, as
  [0 A.D.](https://raw.githubusercontent.com/0ad/0ad/master/source/simulation2/helpers/HierarchicalPathfinder.h) keeps
  regions a chunk. A changed tile is grouped again, and the groups alone are numbered. Refused: numbering every polygon,
  which held the mesh for up to 0.9 ms.
- **Islands are numbered for each set of flags asked for.** The game asks for a path without the pathgrid's links first
  and with them second. One numbering would call a goal that only a link leads to joined, and the first search would run
  to its end.
- **A search for a goal in reach may look at 65,535 polygons**, the most Detour counts to, so a path that is there is
  found. At upstream's 2,048 one question in thirty on land went without its path, and 8,192 still lost some
  (`research/2026-12-31-islands-on-land.md`). The search for the nearest place to a goal out of reach stops at 1,024, as
  it would look at all there is.
- **A path is searched for whole, in the frame that asks.** Refused: the queue of
  [Detour's crowd](https://github.com/recastnavigation/recastnavigation/blob/main/DetourCrowd/Source/DetourCrowd.cpp),
  under which an actor walks on with no answer, and every AI package would have to know it.
- **The path's tolerance is read in the game's units**, as the Lua reference and the callers in pursuit and combat mean
  it. Refused: the mesh's units, where a script's 1 was 34.
