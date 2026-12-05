# What moves under the navigator — 2026-12-05

What the navigator is told moved, what it does with each telling, and what that costs, measured to choose a design
for moving objects rather than one more fix (`docs/architecture.md`, "The navigator's mesh holds an object where it
last rested"), and the same runs under that design at the end. Vanilla's three masters on the desk, the
release build at `e8e2b79fd0` with the placement said at the add, under a trace that was not committed: every telling
of a changed object by its cause, the mesh manager's answer, every tile job and every tile build by stage. Two runs: a
film that stands thirty seconds at Vivec and thirty at Hla Oad (`film --keys`), and the whole tour
(`./omw release tour --every=1`).

## Who moves

- **One object in a thousand, and every one by a script's turn**: the tour added 170,701 objects to the navigator
  and told it 44,997 times of about 160 of them, under 30 record ids: 41,473 by `Rotate`, 3,401 by a move and 123 by
  an animated collision shape. They are floating scrap wood, crates, barrels, bottles, rowboats and gondolas, a
  streetlight, a crank and Holamayan's cover. One animated shape was told (`blight cloud`) of the 13 added, nine of
  them silt striders that never were. No door swung: a tour opens none.
- **`Float` swings two degrees either side of the content's pose and returns to it**: up for a second, down for two,
  up for one, then `SetAngle x, GetStartingAngle x`. It is told on every frame the game is not in a menu.
- **Vanilla's scripts that could**: of 1,231 script texts, 21 name `Rotate`, 7 `SetAngle`, 5 `Move`, 5 `MoveWorld`,
  1 `RotateWorld`, 8 `SetPos`, 6 `SetScale`, 12 `Position`, 57 `PositionCell`, 390 `Disable` and 300 `Enable`, on
  actors as well as objects. The six that name `SetScale` are the spriggans', which are actors and stand in no mesh.

## What a telling does

- **A tile under one is built again 3.8 times a second for as long as its cell stands**, which is the
  `min update interval` of 250 ms. Standing at Vivec, 12 tiles are built 45.6 times a second at a median of 8.3 ms,
  0.35 of a core; at Hla Oad 6 tiles 22.9 times a second at 5.4 ms, 0.12 of a core. That is one agent's size: the
  tour met 22, the default's 98.3% of its 139,656 jobs.
- **Nothing else was built**: all 1,220 builds of the stand were over a mesh that holds what moved, and every other
  tile came from the cache or the store.
- **Upstream's cumulative bounds stop under half**: of the stand's 15,496 tellings, 79 were the pose the object had,
  6,989 fell inside the bounds it had swept since the last build and 8,428 marked its tiles as changed.

## What a build costs by stage

- **Rasterization is a fifth of a build**: over the tour's 9,279 builds, 44.7 s, rasterization took 22%, the three
  span filters 15% and the rest, from the compact heightfield to the detail mesh, 63%, at a median of 5.0 ms; over a
  mesh that holds what moved, 30%. Mononen's "up to 90%" is for tiles of six metres; a tile here is 870 units across.
  A kept heightfield of what stands would save under a third of a rebuild.

## What a save's own rule would mark

- **A sixth of all objects before anything moved**: `MWWorld::CellStore` writes a reference to a save when its
  reference or its data `hasChanged` or no content file made it. In a new game 26,959 of the tour's 170,701 adds
  already had: 1,504 doors, 827 other scripted objects and 24,628 more whose data alone had changed.

## What a bake before play costs

- **85 s on the desk for one agent's size**: `openmw-navmeshtool --process-interior-cells=1` over vanilla made
  164,924 tiles of the default size and wrote 156,508 of them, 624 MiB. The tour met 22 sizes.

## What others do

- **What moves is not in the mesh while it moves, and is baked when it stops**: "My preferred way to handle moving
  obstacles ... would be to use velocity obstacles for them. Once the obstacle stops it should be baked into the
  navmesh" (Mononen, [handling temporary obstacles](https://digestingduck.blogspot.com/2010/08/handling-temporary-obstacles.html)).
  Autodesk's Navigation chooses "primarily on whether or not the obstacles are moving", and switches an obstacle into
  the mesh when its body sleeps and out when it moves again
  ([Autodesk](https://help.autodesk.com/cloudhelp/ENU/Navigation-SDK-Help/nav-help/using_obstacles_and_tagvolumes.html)).
  Unity's obstacle carves only when stationary by default, after a time to stationary, and its hole is removed while
  it moves ([Unity](https://docs.unity3d.com/Packages/com.unity.ai.navigation@2.0/manual/AboutObstacles.html)). Godot
  calls an obstacle baked into the mesh "ill-suited for usages where the position is changed every frame, as the
  constant rebuild has a high performance cost"
  ([Godot](https://docs.godotengine.org/en/4.4/tutorials/navigation/navigation_using_navigationobstacles.html)).
- **What is kept is the bake of what stands**: Unreal's `Static` and `Dynamic Modifiers Only` keep the mesh built
  with the level, and only `Dynamic` rebuilds tiles for geometry
  ([Epic](https://dev.epicgames.com/documentation/unreal-engine/overview-of-how-to-modify-the-navigation-mesh-in-unreal-engine)).
- **A cached tile for cheap rebuilds is for simple obstacles**: Recast's tile cache is "best for simple obstacles
  like crates and barrels which can move or are added and removed", marked over compressed layers as an area, and a
  house of several floors goes through "the regular Recast process"
  ([recastnavigation group](https://groups.google.com/g/recastnavigation/c/F9mRO_eimEI)). It marks boxes and
  cylinders as blocked and adds no surface to walk on.
- **Those engines steer round what moves; this one does not**: the actors here avoid one another and back out of
  where they are stuck (`mwmechanics/obstacle.cpp`), and nothing steers them round a moving object.

## With the mesh holding what rests

The same film and tour with an object held where it last rested, under a trace of every tile job, build and rest.

- **Standing builds nothing**: the film over an empty store ran 1,416 jobs, each a tile's arrival, and none in the
  thirty seconds it stood at either place, against 1,220 builds a minute before; no mesh held what moved. Flown again
  over the store that flight left, 1,423 jobs built 7 tiles and a third flight 12, each in the first 50 ms and a tile
  of the place the film starts at that the flight before had not reached. The tiles under the floaters were read.
- **A tour builds 8 tiles over what moved against 236**, 0.07 s against 1.2: 141,284 jobs and 9,195 builds in
  44.0 s, against 139,656 and 9,279 in 44.7. Its land flew at 1.92 ms a leg's median and 14.69 at the p99 against
  1.97 and 14.67, its rooms at 1.19 and 1.79 against 1.20 and 1.77, with no fault and the same 84 costs and marks.
- **What rested elsewhere did stop**: six signs over Vivec, which `SignRotate` swings only within 2,000 units of the
  player and leaves where they are past it, and in a second tour four objects of a room, turned in the frame it was
  entered and not told again.
- **A tour's 5,298 jobs that change a tile already made are a cell arriving beside it**, over 5,083 tiles, but the
  8 under the signs.
