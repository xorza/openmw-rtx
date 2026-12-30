# One navigation mesh or several, and what a tile holds — 2026-12-30

Whether one mesh can serve every size of creature, what building for each size costs, and what the stored tiles are made
of. Vanilla's three masters, a high-end laptop CPU, the release build at `80ffbc79d7` with trial edits that were not
committed. Other work ran on the machine, so a time is read against its neighbour and not alone.

## The sizes

Two flights of vanilla's tour asked for 22 sizes, all but one of them indoors alone. In Recast's voxels they are 21
different pairs of radius and height.

- **14 of the 21 others fit inside a person**, who is 7 voxels in radius and 20 in height.
- **7 are wider or taller**, up to 13 voxels in radius and 29 in height.
- **Rounding the tile's key to voxels merges one pair**, so it saves next to nothing.

## One mesh with sizes marked in it

Each patch of floor is marked with the largest of three sizes that fits, before Recast makes its regions. A search
leaves out the patches too tight for its walker, by the flags Detour's own filter reads. The sizes: small (radius 4,
height 9), a person (7, 20) and large (13, 29). Over every interior, 24,858 tiles:

| | polygons | CPU after the voxels |
|---|---|---|
| small alone | 366,260 | 50.8 s |
| a person alone | 244,411 | 41.2 s |
| large alone | 145,398 | 28.5 s |
| the three added | 756,069 | 120.5 s |
| one mesh, three sizes marked | 1,186,497 | 66.5 s |
| one mesh, a person and large marked | 528,926 | 42.0 s |

The floor each size may use is the same to 0.5%. Of the marked mesh, a person's search walks 542,256 polygons, 2.2 times
its own mesh. Its floor falls into 44,582 separate pieces in place of 41,842.

9,000 pairs of points in the 150 interiors with the most tiles, each asked of both:

| walker | mesh | whole paths | median, µs | mean, µs | p99, µs |
|---|---|---|---|---|---|
| a person | its own | 3,122 | 2.8 and 5.8 | 5.8 and 11.3 | 50 and 85 |
| a person | two sizes marked | 3,088 | 10.1 | 30.1 | 215 |
| a person | three sizes marked | 3,093 | 11.3 | 34.1 | 235 |
| large | its own | 1,698 | 1.2 | 2.7 | 25 |
| large | three sizes marked | 1,684 | 3.6 | 7.8 | 71 |

- **The marked mesh loses about 1% of the paths there are** and finds none that are not. In 117 searches it ran out of
  the 2,048 nodes a search may hold, which a person's own mesh never did.
- **Path lengths agree**: 1% longer at the median, and within 8% at the 99th percentile.
- **Two runs of one mesh differ by a factor of two in time**, so the slowdown is three to six times, no nearer.

## One mesh of the bare floor, measured for width

The other way to one mesh: it is built with no width taken off, for the lowest creature, and each polygon keeps how wide
a body passes between each two of its edges. The widths come from Recast's distance to the nearest wall, by voxel. A
search enters a polygon by one edge and leaves by those wide enough. Any size may ask, and none is built.

Over every interior it has 753,924 polygons, against 756,069 for the three separate meshes, and three times a person's
own. The same 9,000 pairs of points for each size:

| walker | whole paths, own mesh | lost | found where its own mesh has none | mean, µs | own mesh, µs |
|---|---|---|---|---|---|
| small (4, 9) | 3,673 | 104 | 41 | 13 to 15 | 9 |
| a person (7, 20) | 3,122 | 80 | 36 | 8 to 15 | 6 to 11 |
| large (13, 29) | 1,698 | 56 | 127 | 3 to 7 | 3 |

- **The width is what decides**: without the check a person is given over 4,600 paths in place of 3,122.
- **The losses have more than one cause.** Up to 49 pairs a size are not joined on the bare floor at all. Others are off
  by a voxel or two. The rest are the trial's: it guesses afterwards which voxels a polygon came from, and each mend of
  that guess moved the count. The voxels themselves were not asked, so which mesh is right in each case is not known.
- **The start and the goal were taken as fitting**, which can only add paths.
- **Height changes the widths.** For heights of 9, 20 and 29 voxels, 46% of polygons keep one row of widths, 34% need
  two and 20% three.
- **One row for every polygon cost 63 s of CPU**, by code written to be right and not fast, beside 73 s for the mesh.
- **Not tried, here or below**: rays, random points, water, the world outdoors.

## The bare mesh held against the voxels

The trial above guessed which voxels belong to a polygon. This one is told, and is judged by the voxels: a body may go
from one point to another if a flood over cells far enough from a wall, across the tiles' seams, joins the two. The same
9,000 pairs of points a size, 150 interiors.

| walker | one bare mesh, right | a mesh of its own, right |
|---|---|---|
| small (4, 9) | 9,000 | 8,972: 4 paths lost, 24 that are not there |
| a person (7, 20) | 9,000 | 9,000 |
| large (13, 29) | 9,000 | 9,000 |

Three things made it exact. Each cell belongs to one polygon. The width between two ways out is read off the cells. A
border shared by two polygons counts as two openings wherever one of them joins its two parts less widely.

**A path keeps its distance.** The line is first led through the widest cell of each opening, then cut short wherever a
straight walk over the cells is wide enough all along.

| walker | paths | nearer a wall than the body by over one voxel | the same, a mesh of its own |
|---|---|---|---|
| small | 3,653 | 0 | 1,349 of 3,673 |
| a person | 3,122 | 0 | 1,216 of 3,122 |
| large | 1,684 | 0 | 512 of 1,698 |

The paths are 1 to 3% longer at the median, and up to 21% at the 99th percentile.

**It is much slower than the inexact trial said.** Means, in µs:

| walker | search | the line after it | search on a mesh of its own |
|---|---|---|---|
| small | 110 to 136 | 71 to 76 | 10 to 17 |
| a person | 73 to 143 | 85 to 168 | 6 |
| large | 32 to 50 | 105 to 134 | 7 |

- The worst search took 6.2 ms, and one on a mesh of its own 0.4 ms.
- 19 µs of a search are floods over the cells of the first and last polygon. A person's settles 474 openings.
- None of it was written to be fast. The search on a mesh of its own also finds the nearest polygon, which the other
  leaves out, and its line was not timed.

**It needs the wall distances kept**, a byte a cell: 75 million cells for the 150 interiors, 30 to 34 MiB packed with
LZ4. The widths are 3 to 4 MiB more. Both were made for one height a run: another height needs its own.

## Where a build's time goes

A profile of the interiors' bake. Clipping and filling triangles take 37%, and gathering them about 6%: neither depends
on the walker's size but for the water. The ledge filter takes 11%, the compact field 6%, erosion 6%, and what makes
regions, contours and polygons the rest.

## What a stored tile holds

All 164,478 tiles of vanilla's bake; the shares are of a sample of 24,000.

- **8,000 hold no mesh**, and about one in seven of the rest is one flat square, the same but for its place.
- **Polygons**: 9 at the median, 54 at the 99th percentile, 140 at the most. The mesh keeps room for 4,096.
- **Of the unpacked bytes, 41% are the detail's vertices**, which repeat each polygon's corners as floats in the world's
  coordinates. The polygon arrays are 1.9 times as long as they need be: they are sized before Recast merges triangles.

| | on disk |
|---|---|
| today, a file a tile | 656 MiB, of 235 MiB payload |
| today's payload, 89 tiles a file, LZ4 | 193 MiB, 159 at its high setting |
| a compact tile, 89 a file, LZ4 | 130 MiB, 111 at its high setting |
| a compact tile, 89 a file, zstd | 92 MiB |

The same day, on 20,000 tiles of the new build (`TileMesh`, 1.5 KB unpacked at the mean), taken in the order they were
written, on a laptop's NVMe drive. The reads are cold for the files' bytes and warm for their names:

| a tile | a file a tile, LZ4 | 89 a file, LZ4 | 89 a file, high setting |
|---|---|---|---|
| compress | 2.5 us | 2.1 us | 37.4 us |
| write | 17.0 us | | 0.4 us |
| read | 15.5 us | | 1.2 us |
| decompress | 0.8 us | 0.3 us | 0.3 us |
| all 20,000 on disk | 83.8 MB | 15.2 MB | 11.9 MB |

The compact tile keeps local 16-bit vertices, trimmed arrays, and an equal tile of the same file once. The files would
be 2,875. Grouping was by the tile's coordinates, so interiors stood mixed in it.
