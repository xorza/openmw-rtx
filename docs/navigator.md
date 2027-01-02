# The navigator

*(user)* marks a decision the user made.

The navigator knows where actors can walk. It cuts the ground into square tiles, works out the polygons to walk on
in each, and finds paths over them. The tiles of the whole world are built on the first start's loading screen. Play
builds the few those lack: where a script changed something, for a creature a script brought, and at the edge of the
loaded cells.

Figures not cited below are in `.notes/research/2026-12-05-what-moves-under-the-navigator.md`,
`.notes/research/2026-12-05-a-crossing-waits-behind-tiles-built-again.md` and
`.notes/research/2026-12-05-what-a-wait-for-the-navigator-holds.md`.

```
types                  what the settings, the AI and Lua name; below openmw-components
  ↑    ↑
polygons graph         triangles to voxels to polygons │ tiles joined, and the search over them
  ↑    ↑
tile                   one tile, from plain values, by way of both
  ↑    ↑    ↑
scene store mesh       physics' shapes │ memory and disk │ the tiles round the player, over graph
  ↑    ↑    ↑
navigator              the schedule, the threads, and what they keep in step
debugdraw              the mesh and its ground as an overlay draws them
```

```
main thread     Scene ── objects at rest, land, water, links
                  │ gather
worker          TileGeometry ── triangles, water, links of one tile
                  │ fillVoxels                              only where a size misses the store
                VoxelField ── solid ground, no water
                  │ buildPolygons, for each size            water, headroom, width
                TileMesh ── one block, the same in memory and on disk
                  │ makeGraphTile                           doors and pathgrid links
                NavMesh ── one a size, locked only to swap the tile in
```

- **Each folder is a library that names the others it uses**, so a tile is built and tested with no physics, and a
  scene knows nothing of polygons. `SourceTreeTest` holds that, and a rule of
  `apps/components_tests/nav/sourcerules.cpp` keeps physics in the scene.
- **The polygons and the search are Recast and Detour, written again as the fork's own code** *(user)*, from OpenMW's
  fork of them and cut to what the game calls. Building a tile is nearly all theirs, and as a library beside the tree
  their stages could not be redesigned with the code that needs it. The cost: a later fix to either is read and written
  again by hand. They are two libraries, named by what they do, and neither knows the other.
- **The graph owns its tiles, each made of its `TileMesh` as it is put in.** Detour borrowed a block of bytes, as its
  tiles may come from a file, and every load wrote that block only to parse it again. What the store keeps and what a
  search walks may now change apart.
- **Two polygons as near to a place are told apart by their numbers.** Detour left it to the C library's sort, so two
  systems could start a path on two of them.
- **A search looks at the tiles there are, not at every place its reach covers**, as a script says how far off a goal
  may be, and may say anything.
- **Each step is a function of what it is handed**, with no thread, lock or clock. Tests on plain values hold width,
  headroom, slope and the seam between two tiles.

## The scene

- **The navigator's mesh holds an object where it last rested** *(user)* (`Nav::SceneEdit::settle`): built
  at each moment, a tile under a floating scrap was built several times a second. The cost: what travels and never rests
  stays where it last did. Refused: out of the mesh while it moves, as Unity has it, which is right where agents steer
  round what moves, and nothing here does; a kept heightfield, for the smaller part of a build.
- **Water a script moves rests as an object does** (`Nav::SceneEdit::moveWater`), as a script drains a room a little
  each frame. Its tiles are kept across sessions: the level it is left at is the same for everyone who plays on.
- **A door's links are placed by the ground that is there now**, once every cell round the player stands and again with
  any change to the scene (`Scene::updateNavigator`). Refused: placing them as the door is inserted, which knows nothing
  of the next cell's land.
- **A rest is `min update interval` of the world's own time.** Refused: a wall clock, which takes a pause for a rest and
  makes two runs differ; one step untold, which a script on a timer defeats.
- **A tile is built from what the scene holds** (`Nav::ShapePart`), so a build made for another reason takes no pose in
  mid-motion, and no thread reads a shape physics is moving.
- **A change to the scene is a member of the lock it is made under** (`Nav::SceneEdit`), so one made without it does not
  compile. Refused: upstream's guard, an optional argument every call could leave out. An edit opened inside another is
  part of it, as loading a cell runs the game's own code, and a creature list places its creature there.
- **Each tile's ground is gathered anew.** Refused: upstream's kept triangles a tile, which went stale where a change
  came as they were being made.
- **Gathering buffers live with the worker.** Gathering runs under the lock an edit waits on, and a test holds it to
  no allocation. Keeping the entire build on a stack per worker held 3 MB each and saved no measurable time in play.
- **A tile builder lasts for one place during preparation and one job in play.** Reusing the span pool and the open
  field across tiles and walker sizes avoids most of the [page faults during
  preparation](../.notes/research/2027-01-01-cold-navigation-builds.md#compact-tiles). Finishing the job releases the
  largest buffers even if the worker sits idle afterwards.
- **The objects of a tile are found in Boost.Geometry's tree** *(user)*, upstream's choice too. The lookup runs under
  the lock an edit waits on. Refused: a plain list, 5 to 12 times slower at 900 and 5,000 objects; the 28 packages the
  library brings to the dependency set cost a player nothing.
- **Land is cut along the diagonals physics cuts it along** (`collectTriangles`), so a path and the feet that walk it
  are on one ground. Half of all squares differed before.
- **Water without bounds is wherever there is ground**, on every side of the world's middle. As a cell of the largest
  size it covered the quarter where both coordinates are above nought.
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

## The mesh

- **A mesh a size** *(user)*, as
  [Unity](https://docs.unity3d.com/Packages/com.unity.ai.navigation@2.0/manual/NavMeshSurface),
  [Godot](https://docs.godotengine.org/en/4.5/tutorials/navigation/navigation_different_actor_types.html) and
  [Unreal](https://forums.unrealengine.com/t/how-do-i-set-up-navmeshes-for-characters-of-different-sizes/280867) have it
  and Recast's author [advises](https://groups.google.com/g/recastnavigation/c/4iMNK-lOQZM). Refused: one mesh for every
  size, which was built and is exact, but is still one a height, takes a hundred times the memory, and needs a search of
  our own (`.notes/research/2026-12-30-one-navmesh-made-fast.md`); one mesh with sizes marked in it, which makes a
  person's search three to six times longer and loses 1% of paths
  (`.notes/research/2026-12-30-one-navmesh-or-several.md`).
- **Sizes are exact, not rounded into classes.** Rounding is the
  [usual answer](https://arongranberg.com/astar/docs/multipleagenttypes.html) to many sizes, and turns a creature away
  from gaps it fits. A vanilla room holds too few to need it.
- **Equal ground makes one tile wherever it lies.** It is laid out from the tile's own corner and cut to one box, the
  same for every tile, so a key names no place and no worldspace. Heights stay the world's, since water and links are
  told in them.
- **Sort triangles by their final vertex numbers.** Numbering the vertices in coordinate order preserves the order
  of the triangles and the tile key. A worker keeps a table of recently seen corners. It checks each hit, normalizes
  signed zero and folds any missed duplicates into the same number when sorting.
- **Land has no water under it.** Morrowind's land has no holes, so what lies below it is solid, and no path led to the
  water there. Under a bridge or a floor the water stays. The cost: content that puts a place to be reached under its
  land in an outdoor cell gets no water there. Refused: leaving the water out only where all of a tile's land is above
  it, which keeps pockets under every shore; land voxels down to the field's bottom, where water would win
  over a steep slope.
- **The voxels' bottom lies on a whole voxel of the world**, so a floor is cut the same whatever lies under it. Refused:
  the lowest point in the tile, by which rubble in a cellar moved the floor above it.
- **Each cut starts at the last intersection.** Between corners a triangle keeps crossing the same two edges.
  The two crossings can share a SIMD instruction when each edge keeps its direction. Interpolating from the
  original vertices instead would change which voxels those edges touch through rounding.
  A row can fill whole columns together when every cut falls strictly inside it and even the rounded intersections
  stay in a single voxel of height.
- **The highest solid span lives in the column.** The next triangle often touches the top, especially where many
  floors overlap. Lower spans share a pool. A flat row clear of all the tops can move them into the pool together
  without changing their order or links. Only the highest span touched can raise a new span's top, so merging it
  last preserves the bottom-up choice of area. The finished field stores each column bottom up.
- **Only land seals a column from below.** Water below the entire field can be dropped as soon as land covers
  every column. A gap in the land needs the per-column test even if an object fills it. A sheet clear of every
  top can be appended directly. A sheet that touches a top must merge with it.
- **Heights are counted in 32 bits** *(user)*, in the field, in the stored tile and in the tree a tile is searched by.
  A mod can park an object far under a room, in a tile the room stands in, and sixteen bits refused the whole tile, its
  floor included. Ground is an error only past the height at which a `float` no longer tells half a voxel. Refused:
  leaving out the part further off, which drops ground that may be real; a tile a part, as Detour's layers are, which
  puts a layer into every key of the graph and the store for a case this rare.
- **The ground is cut into layers** *(user)* (`Nav::cutRegions`): sweeps of rows, each joined to all beside it that lies
  nowhere over it. Recast's notes call this the "good choice to use for tiled navmesh with medium and small sized tiles"
  ([Sample_SoloMesh.cpp](https://github.com/recastnavigation/recastnavigation/blob/v1.6.0/RecastDemo/Source/Sample_SoloMesh.cpp)),
  as ours are. Refused: the watershed, best for a mesh of large open ground built ahead, which cost 13% of the whole
  build more and lost as many ways; monotone sweeps with its tidying, as fast but with more polygons, code and lost ways.
- **Floors are joined both ways or not at all** (`polygons/openfield.cpp`). A creature lower than its step gets down
  from a floor onto one whose own way up leads to the floor beneath the first. Joined one way, a region lay over itself
  or fell apart, and its outline with it. Recast keeps such links.
- **What an outline holds no ground in is left out** (`polygons/contours.cpp`): a line out and back, and a hole that
  simplifying left no area. A hole is told by the edge walked round it, as the corners kept of a thin one may show none.
  Taken for the region's outline, such a hole took the real holes to itself and the ground was cut as if it had none.
  An outline of ground that comes out flat stays: the strip it stands for is walked, and most of them join two others.
- **A cut between two corners is looked at from both**, as O'Rourke has it and Recast does not. A corner that a hole is
  joined at stands twice in the outline, and from one end alone the wrong one of the two will do.
- **Each region along an edge keeps the same corners of it** (`polygons/contours.cpp`), one that a third region but
  touches too. Recast keeps such a corner for one of the two alone, and at the foot of a stair nothing joined them.
- **A tile's border is its walker's radius and three columns** (`Nav::getBorder`), Recast's own rule. Refused: one width
  for all, which is more ground than most need, or, at a person's, holds the largest creatures to less than their size.
- **The voxels are filled at the widest border the setting allows, and each size opens its own out of them.** Refused:
  the widest of the sizes that share a tile, as a column's edge would then round another way with the company it is in,
  and one key would stand for two meshes.
- **Regular floors are checked together.** The range of a floor and its four neighbours must fit one step, with
  enough clearance even after that step. Where that holds and every floor survives, adjacent columns connect in
  order. If it holds throughout a layer of one area and erosion leaves the border connected, the outline is the
  tile rectangle. The layer can borrow the original heights across a narrower border if its rows have a fixed stride.
- **Stacked floors are visited in height order.** A gap too low for the current floor stays too low for every
  higher one. Once a ledge test finds a gap above the walker's head, a second floor on that side is out of
  reach unless the step can exceed the walker's height.
  When joining regions, only the layer being extended needs its occupied columns marked. A deep stack
  would otherwise cost a comparison for each pair of floors in every column.
- **Edge matches keep their order.** An edge mask rules out pairs of polygons with no bits in common. The rest
  need an exact comparison of endpoints. A folded outline can share several edges, so even when testing every
  corner together we take the last matching edge of the first polygon and the first of the second.
- **Height detail checks four samples against one triangle at a time.** The slope is shared across the SIMD lanes.
  The order of operations within a sample and the first sample chosen on a tie determine the next triangulation.
- **The height detail is one triangulation that takes a vertex at a time.** A vertex divides the triangle it lies in,
  and edges are turned until no triangle has a vertex in its circle, as Lawson does. Vertices stand on a grid of 4,096
  to a column, where the side of a line is exact, so the triangles cover the polygon once at every step. Recast looks
  for each triangle anew among all vertices and settles near ties by a tolerance: triangles lay over each other or went
  missing. Refused: holding every new edge against the rest where that happened, which still left a few.
- **A polygon with no vertex inside is cut as Recast cuts it**, by the shortest way around. Refused: the rule of the
  inside there too. It leaves 17 columns in 130 million more than a unit off the ground in place of 375, but moves
  heights that upstream's integration suite holds to a tenth of a unit.
- **Beside a ledge, an edge keeps to the floor nearest its own line.** An edge is cut straight and may cross a column of
  the floor above or below, of the same region by another way around. Another floor is what no walk joins within the
  contour's error, as far as the polygon's own can lie. Refused: the height one column further in, which in a sliver is
  already past the other side, and the touching columns alone, as the polygon's floor may be two away.
- **A sample with no ground near it is no height.** An edge keeps its own line there, and inside a polygon the sample is
  left out. Recast takes its mark for a missing height as a height, which put a peak as tall as sixteen bits count into
  the detail. No tile of the content sampled has such a place; random scenes do.
- **A path may come nearer a wall than the body by the contour's error, 1.3 voxels**, and a test holds it to that. A
  smaller error means more polygons.
- **A link's end joins the nearest ground it sees.** The mesh ends a walker's radius and the contour's error from a wall,
  and in a corner of 60 degrees twice that. Ground that far may lie behind the wall, so it is looked for while a tile is
  made, when the triangles the walls are made of are still at hand. An end that sees none joins what a walker touches it
  from, as a sill or a door frame often stands before both sides.
- **Every tile whose border reaches an end offers its ground, and the graph takes the best.** A tile's border is no wall,
  and the room an end stands in may have its ground past it alone: for the widest walker that was one in eight of the
  ends that joined nothing. Within its border a tile knows every triangle, so what it says an end sees is so. Refused:
  the tile the end lies in, as Detour has it, and it joins that tile to the eight round it alone, which dropped every
  link that passes over a whole tile.
- **Ground beyond a walker's touch must see the link's other end too.** Else the way from one landing to the other cuts
  the corner of a wall the link passes by, as one in fifteen of such links did for the widest walker. Refused: looking
  past the nearest ground an end sees for some that sees both ends. In a narrow doorway that is the far side, and the
  near side lost its way.
- **A door's end reaches no further than a walker's touch** *(user)*. A walker that lands far aside crosses the doorway
  at a slant.
- **The mesh keeps units of its own.** The game's would spare the conversions, but the searches and the height detail
  hold tolerances told in the mesh's, and they could no longer be held against Detour's answers to the bit.
- **A size too wide for a tile's border paths at the widest that fits.** Its tiles did not join before.
- **A tile has one layout in memory and on disk.** The reader checks the whole block before the graph uses it.
  Like [Detour](https://github.com/recastnavigation/recastnavigation/blob/main/Detour/Source/DetourNavMeshBuilder.cpp#L367-L387),
  the detail mesh reuses the polygon's corners. Its extra vertices and triangles follow polygon order, so their
  counts give all the offsets. Half precision would change which voxels a triangle touches.
- **Detail bounds retain the rounded border offset.** Cropping a field and then adding back the remaining
  border need not give zero. The tile keeps the common horizontal remainder. Adding it before translating to
  world space preserves the original rounding even on a cell boundary. Detail heights start one voxel above
  the polygon origin. [Measurements and
  comparisons](../.notes/research/2027-01-01-cold-navigation-builds.md#compact-tiles).
- **A navigator tile with no mesh is kept as one** *(user)* (`Nav::TileMesh::isEmpty`), and a build that failed is
  not. Refused: writing whatever came back empty, which keeps one failed build for every session after; telling the two
  apart by an error log.
- **The mesh covers the widest circle of whole tiles it has room for** (`Nav::TileReach`), 1,009 of 1,024. Upstream's
  circle held 1,033, and Detour, which searched it then, refused the last nine.
- **A navigator's mesh is asked whether it holds a tile, and nothing beside it keeps count** *(user)*
  (`Nav::NavMesh::getState`). It tells a tile with nothing to walk on from one it was never given, and a wait stands on
  either where it has changed: ground may have come to it. Refused: upstream's set of present tiles, kept by hand, under
  which waits passed tiles no mesh held; that set mended, as upstream mended it once more
  ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598)), which leaves the copy for the next path to miss.

## The store and the preparation

- **The navigator's tiles in the content store** *(user)* (`Nav::TileStore`): a tile is keyed by
  everything it is built from, by value (`.notes/research/2026-11-10-navmesh-cache.md`). Refused: SQLite; a key of model
  paths and transforms.
- **The world's tiles are built on the first start's loading screen** *(user)* (`MWWorld::NavMeshPreparation`), after
  the content, so play reads what it would have built. A quit stops it, and the next start goes on from the places
  stored. A separate tool would need a second reading of the world. The
  [cold build measurements](../.notes/research/2027-01-01-cold-navigation-builds.md#second-pass) cover two worker
  counts.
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
- **A place whose preparation failed is tried again only when the world is prepared again.** Play builds its tiles as it
  comes there, and keeps them. Refused: trying at every start, which keys the whole world each time for one damaged
  plugin.
- **Two builds give the same bytes on one system, and need not on two.** Windows builds as many polygons from the same
  content with another digest; the system's own sine and cosine are the likely cause, not proven. No store moves between
  systems.
- **A place's tiles are one file, and what play builds a file a tile.** The first tile asked of a place brings the rest
  into memory. A place's file is written and read ten times faster than its tiles apart, and takes a sixth of the disk
  (`.notes/research/2026-12-30-one-navmesh-or-several.md`). Refused: one large pack, which must be rewritten or grow;
  LZ4's high setting, 18 times slower to save a tenth.
- **Each place has one mesh buffer in memory.** The reader aligns each block for typed access as it fills the buffer.
  The shared place owns the bytes for as long as any of its tiles is in use. The gaps stay off disk.
- **The ground key is independent of the stored tile format.** The corpus takes its sample by this key. Repacking
  the same mesh must keep the same sample and benchmark inputs. The tile and place keys carry the store version.
- **A place is named by its tiles' keys.** After a content change every place is gathered again, and only those that
  changed are built. Refused: a record a place of what it was made from, since one plugin can change any record.
- **An index in memory finds a tile's place, and stands for "prepared"** (`Nav::PlaceIndex`). It is written
  last, under a key of the settings, of the stamps of the content files and models, and of the records themselves, which
  a load script changes with no file (`MWWorld::makeNavMeshContentKey`). A stamp that lies costs a build and never gives
  a wrong tile. Refused: asking by the cell a tile lies in, which carries the cell through the scene, the job and the
  store.
- **Tile keys and place numbers stay in separate arrays.** This keeps padding out of the index and place numbers
  out of the search. The high bits of a key select a short range for binary search, as in the
  [Git pack index](https://git-scm.com/docs/gitformat-pack). The prefix table is cheap to derive at load.
- **The running game goes on writing the navigator's tiles** *(user)*: those a script changed, those of a creature a
  script brought, and those at the edge of the loaded cells. Refused: building each of these up front, at every size.
- **A tile that holds what moved is never kept** *(user)* (`Nav::TileGeometry::mHoldsMoved`), as Unreal keeps a baked
  mesh and applies what moves at run time. Refused: a cap on the store, which still writes them
  (`.notes/research/2026-12-05-the-navigators-tiles-over-eight-flights.md`).
- **Every other tile is kept, one that changed after it was first made too** *(user)*. Refused: upstream's rule for its
  database: a tile at a cell's edge is changed by the cells arriving beside it at every crossing, and was built from
  nothing each time.
- **The tile is what the cache answers with, and a place what it holds** (`Nav::TileCache`), so no caller meets a pack
  without its tile. What it keeps and lets go is in `memory.md`.
- **The worker reads a stored tile itself**, as a read costs less than the build it saves. Refused: a thread for the
  reads, which gave each job a second state.

## The schedule

- **What waits is one flat array, a slot a tile round the player** (`Nav::TileWindow`). A look for the next job reads
  1,369 slots, beside a build of milliseconds. Refused: upstream's three queues and their keys, which each had to be
  kept in step.
- **A navigator job is of an area's tile, for every size at once**, so its ground is gathered and voxelized once. A job
  taken before the player left for another worldspace ends as nothing. Refused: a job a size, which voxelized one ground
  for each.
- **The navigator's worker serves what a wait stands on first** *(user)* (`Nav::TileSchedule::take`).
  Refused: the mesh's absent tiles first by the straight line, which is not the wait's distance; upstream's draft
  [!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517), which orders nothing until a wait has begun; and,
  measured, a second worker and the waiting frame running its tiles' jobs itself.
- **A navigator job posted while its tile's job is at work waits for that one to end** (`Nav::TileSchedule`). Refused:
  upstream's queue of it, where the worker found the tile locked and put it off by an interval, idle, with a frame
  waiting.
- **A tile a mesh lacks is due at once, any other an interval after its last build** (`Nav::TileSchedule::getDue`), so
  no wait stands on a delay *(user)*. It is worked out from what the slot holds. Refused: a stored time, which each
  change of the slot had to correct: a job that took a tile's ground away did not, and a loading screen waited the
  interval out.
- **No tile has a revision.** Every change is posted, and a post never joins a job already at work, so no build is older
  than the last change. Refused: a wanted and a held revision, two copies to keep in step.
- **The game asks for tiles at the loaded grid's edge**, built with one side missing and again when the next cell comes.
  Nothing waits for them. Refused: only the tiles whose cells are all loaded, which cuts the mesh at about 6,190 units
  where actors move out to 7,168.
- **The navigator's thread is not lowered** *(user)*. With every core busy and every tile stored, no frame waited for a
  tile. On a handheld a flight's median frame grew by 0.6 to 0.9 ms, as more tiles are built while it flies. Refused:
  below normal, which cost the handheld the same and fell behind where tiles were missing. Refused: raising the thread
  while a frame waits, which Linux does not let a thread in the idle class do.
- **A navigator that is off is the same class with no threads.** Refused: a stub behind an interface.

## The search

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
- **A search for a goal in reach may look at 65,535 polygons**, the most a node counts to, so a path that is there is
  found. At upstream's 2,048 one question in thirty on land went without its path, and 8,192 still lost some
  (`.notes/research/2026-12-31-islands-on-land.md`). The search for the nearest place to a goal out of reach stops at
  1,024, as it would look at all there is.
- **How far a search looks is no setting**, and a path is as long as it is. Less room only loses paths that are there,
  or cuts one short and calls it whole. Mod lists ship whole settings files, which hold upstream's 2,048 as if somebody
  had chosen it.
- **A polygon is searched once for each link that lands on it.** Detour has one node for all of them, at the place the
  first came in by, so a path went over a link far past its goal and back. Refused: one node that moves to the best
  way's place, which loops for ever over an area that costs nothing; and a node for each edge a polygon is entered by,
  which over the mesh alone made more paths longer than shorter. A landing that is no nearer than another and the
  straight way over from it is left out, which changes no path.
- **A path is searched for whole, in the frame that asks.** Refused: the queue of
  [Detour's crowd](https://github.com/recastnavigation/recastnavigation/blob/main/DetourCrowd/Source/DetourCrowd.cpp),
  under which an actor walks on with no answer, and every AI package would have to know it.
- **The path's tolerance is read in the game's units**, as the Lua reference and the callers in pursuit and combat mean
  it. Refused: the mesh's units, where a script's 1 was 34.

## Seeing it and trying it

- **The mesh is drawn after the upscaler, against the trace's own distance.** Refused: geometry in the trace, which the
  denoiser and the upscaler blur and which cannot hold lines; dumps for RecastDemo, a second way to look at one tile.
- **Everyone's paths can be seen, by how each was found, and an actor aimed at shows its mesh** *(user)*. The chosen few
  show by default and everyone on a key, as a town's paths over its mesh cannot be read. The last actor aimed at stays
  chosen, so looking away to follow its path keeps it.
- **The view reads the actors' paths each time it draws** *(user)*, as
  [RecastDemo](https://github.com/recastnavigation/recastnavigation/blob/main/RecastDemo/Source/Tool_Crowd.cpp) reads
  its crowd's. Refused: calls that tell the drawer to forget, one for each way a walk can end.
- **A line is a quad worked out in the vertex stage.** Wide lines are a feature a device may lack, and a geometry stage
  is slow on some.
- **What holds still is kept on the card by its node**, until a frame leaves it out. Refused: a list of what came and
  went, which goes out of step on the first frame that is dropped.
- **A walker is an ordinary creature of the content, told to travel**, so its path is the game's own. What is drawn
  before the walk is asked by the package itself (`AiPackage::lookForPath`). Refused: a question put together by the
  harness, which would drift from the AI's.
- **`nav` asks the mesh every edge of the content's own pathgrids**, in every cell: the ways its makers meant to be
  walked. The links that carry the same edges are left out of the question, and allowed in a second one for an edge
  with no way, as the game asks. Asking cannot see a creature stuck on what the mesh calls open, so `--walkers` walks a
  few legs, worked out from each cell's doors and pathgrid.
- **A `nav` run is judged by an earlier one**, as many edges have no way for good reason: a locked gate, a wide creature
  in a narrow door. A way that a larger creature has and a smaller has not fails a run by itself, but for one under
  water deeper than the smaller wades: a giant's feet hang far below where a person swims.
- **A walk goes through every lock**, as a locked gate hid an actor stuck behind it: the harness unlocks the cell's
  doors.
- **A walk without a way is let go of after ten seconds.** A door that lands on a walled balcony has its nearest node on
  another surface, and wandering there for minutes says nothing of the AI. Refused: ending it at once, as a goal close by
  is reached without a way; leaving the leg out, which hides a way that was lost.
- **A walk is stuck once ten seconds move it no more than 64 units.** The AI itself gives up on nothing.
