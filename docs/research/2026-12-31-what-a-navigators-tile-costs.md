# What a navigator's tile costs to build

Where the time of the world's preparation goes, and how much of it is work done twice. The release build at
`57e992d14b`, vanilla, an empty tile store, a high-end laptop on which the harness gives the preparation 15 threads. The
trace of each tile and place was a trial edit and was not committed.

## The threads are busy

| | |
|---|---|
| wall | 125.4 s |
| CPU | about 1,870 s, so 14.95 of 15 threads busy |
| first and last thread done | 125.0 and 125.4 s |
| places, the longest | 3.9 s a room, 1.9 s an outdoor cell |
| instructions a cycle | 2.73 |
| branches missed | 0.8% |

No lock, allocation, cell read or disk write shows in the profile. LZ4 takes 0.04%. More threads would help; sharing the
work out better would not. The retired tool built vanilla in 69 s on all 32 logical CPUs, for 2,038 s of CPU
(`2026-12-30-baking-the-navigators-tiles.md`), so the game's own start, with 31, should come near that. It was not
timed.

## Where the time goes

By function, of all samples:

| stage | share |
|---|---|
| rasterizing the ground (`rcRasterizeTriangles`) | 14.7% |
| copying it for each size and adding water (`addGroundAndWater`) | about 7% |
| ledges (`rcFilterLedgeSpans`) | 12.6% |
| compact field (`rcBuildCompactHeightfield`) | 10.8% |
| wearing away by the walker's radius (`rcErodeWalkableArea`) | 8.7% |
| distance field (`rcBuildDistanceField`) | 10.8% |
| regions (`rcBuildRegions`) | 17.1% |
| contours (`rcBuildContours`) | 3.6% |
| heights inside polygons (`rcBuildPolyMeshDetail`) | 12.0% |

The copy's share is its own 3.6% and what is left of `addSpan` once the rasterizer's part is taken out.

## Which tiles

232,620 meshes were built, 6.7 ms each on average and 1.2 ms for the voxels their sizes share. The median is 8.1 ms,
p99 18.8 ms, the longest 87 ms. A repeat was told by part of the key and the radius, so two heights of one radius count
as one: that row is an upper bound.

| | meshes | share of the time |
|---|---|---|
| outdoors | 159,576 | 84% |
| rooms | 73,044 | 16% |
| a person's radius | 192,982 | 91% |
| ground of two triangles | 25,552 | 9.9% |
| nothing to walk on | 10,917 | 0.3% |
| built before in another place, at most | 20,774 | 4.2% |

## The same seabed, 22,000 times

The tiles of two triangles are nearly all one tile: flat ground at -2,048 under water at -1, where a cell has no land.
Each is keyed by its corners, and the corners differ:

```
-108.81  -108.81    979.21   979.20
-108.80  -108.82    979.22   979.20
```

25,182 such meshes have about 22,000 different grounds. `makeRealTileBoundsWithBorder` makes a tile's box in floats of
the world, and `collectPlane` then takes the tile's corner away. A float a few hundred thousand units from the middle
steps by 1/64 of a unit, so one side of the box takes 19 values over 600 tiles.

One tile in forty was kept with its input, 4,531 in all. With each coordinate rounded to a grid, this much of their
time goes to tiles equal to another of them:

| grid, units | equal to another | share of the time |
|---|---|---|
| none | 73 | 1.1% |
| 1/64 | 649 | 10.7% |
| 1/16 | 867 | 14.6% |

508 of the 867 are the one seabed. The sample is by key, so it finds fewer exact repeats than the whole trace does.

## Water under land

Water outdoors has no bounds, so each tile of land has a sheet of it underneath, which a walker is given to swim in. A
person's tiles, by where their ground stands:

| ground | share of a person's time | median | polygons, median |
|---|---|---|---|
| all of it a walker's height above the water | 34.2% | 8.7 ms | 11 |
| on both sides of the water, a shore | 25.8% | 8.3 ms | 20 |
| all of it under water | 23.6% | 7.2 ms | 2 |
| the empty seabed | 10.8% | 7.1 ms | 2 |
| above the water, by less than a walker's height | 2.3% | 8.2 ms | 13 |
| no water at all, mostly rooms | 3.1% | 1.6 ms | 8 |

Low hills of 200 triangles, made for the purpose and timed with and without water far below them, voxels and polygons
together, in a trial edit that was not committed:

| | time | polygons |
|---|---|---|
| hills | 4.8 ms | 1 |
| hills over water | 8.3 ms | 2 |
| hills under water | 7.4 ms | 2 |

So the sheet is 42% of such a tile.

**No path reaches it.** A shore was built at three slopes, of 2, 8 and 60 voxels a column, and at two swimming depths,
for a walker 7 voxels in radius and 20 high. Each time the open water and the sheet under the land came out as two
meshes with no shared edge, 15 to 23 columns apart. Land has no gap, so its height passes through all that lies between,
and Recast leaves out a column with less room than the walker's height. Three gentler slopes did not rise far enough in
one tile to have a sheet. Not tried: a cell of land beside one without any, where the land does end.

## What the benches build

`openmw_nav_tilebuild_benchmark` builds one made scene, "a tile in the middle of what the game's come to":

| | the bench | the game's median | p99 | most of 232,620 |
|---|---|---|---|---|
| polygons | 305 | 6 | 58 | 170 |
| bytes | 36,329 | 1,206 | 7,095 | 19,547 |
| polygons built in | 4.2 ms | 7.1 ms | 15.9 ms | 60 ms |

No tile of the game is as large, and the median one takes longer.

## The cache

A tile found among 20,000 and copied out under the lock, at sizes the game has, in the same trial edit:

| bytes of the mesh | |
|---|---|
| 145 | 0.07 µs |
| 2,592 | 0.20 µs |
| 6,195 | 0.40 µs |

`openmw_nav_navmeshtilescache_benchmark` itself keeps meshes with nothing in them.

An outdoor place holds 90 tiles by the median and a room 12, at most 924. A mesh takes 1.7 KB on average.

## Not measured

- **Two changes to Recast** offered to OpenMW's fork ([#5](https://github.com/OpenMW/recastnavigation/pull/5),
  [#6](https://github.com/OpenMW/recastnavigation/pull/6)). A bench that replays the sampled tiles through them was
  built and not run.
- **A thread for every logical CPU**, a handheld, Windows and the Fullrest Repack.
