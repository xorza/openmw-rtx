# One navigation mesh for every size, made fast

Taken on 2026-12-30 in trial code that was not committed, one run at a time on one fast core of a high-end laptop with
other work running. It follows `2026-12-30-one-navmesh-or-several.md`, whose bare mesh was exact and slow. Each time is
the best of three and covers a whole question: finding both ends, the search, and the line.

## What was timed

- **Rooms**: the same 150 interiors and 9,000 pairs of points a size.
- **Land**: four blocks of 28 by 28 tiles, as much as the game loads, with 3,000 random pairs each: a coast, a river
  town, a city on water and mountains. Water lies at each size's own swimming depth.
- **The sizes**, by radius and height in voxels: small (4, 9), a person (7, 20) and large (13, 29). Each has a mesh of
  its own for Detour, and a bare floor of its own height for the one mesh.
- **Right** means what a flood over the voxels says: a body of that width can get there, or cannot.

## Paths

| | | Detour mean | one mesh mean | Detour worst | one mesh worst | Detour right | one mesh right |
|---|---|---|---|---|---|---|---|
| rooms | small | 10.7 µs | 10.6 µs | 216 µs | 146 µs | 8,901 | 9,000 |
| | person | 6.6 µs | 8.9 µs | 150 µs | 97 µs | 9,000 | 9,000 |
| | large | 2.8 µs | 4.1 µs | 134 µs | 75 µs | 8,995 | 9,000 |
| land | small | 110 µs | 52 µs | 299 µs | 491 µs | 10,190 | 12,000 |
| | person | 107 µs | 50 µs | 297 µs | 440 µs | 11,586 | 12,000 |
| | large | 79 µs | 51 µs | 378 µs | 641 µs | 11,096 | 12,000 |

- **No path of the one mesh comes nearer a wall than the body by over a voxel.** Of Detour's, 16 to 49% do.
- **Its paths are 2 to 4% longer in rooms**, by the median, and as long on land.
- **Detour is quick on land because it gives up.** It stops at 2,048 nodes and loses 414 to 904 real paths of 12,000.
  With 8,192 nodes it loses 0 to 94, and its mean is 209 to 297 µs.
- **1,313 of the small size's land paths join what the voxels do not.** The cause was not traced.

## Rays and random points

| | | Detour mean | one mesh mean | Detour worst | one mesh worst |
|---|---|---|---|---|---|
| ray | rooms | 0.25 to 0.35 µs | 0.06 to 0.07 µs | 1.5 µs | 0.5 µs |
| | land | 0.26 to 0.32 µs | 0.08 µs | 2.0 µs | 0.5 µs |
| random point | rooms | 0.7 to 1.1 µs | 0.8 to 0.9 µs | 9.5 µs | 20 µs |
| | land | 0.8 to 1.0 µs | 1.4 to 1.8 µs | 14 µs | 34 µs |

A random point on land takes 1.5 to 2.0 times Detour's mean, and its worst 2.2 to 4.8 times; in rooms the worst is 0.8
to 4.0 times. The time goes into points drawn where the walker cannot get.

## Detour with more nodes and numbered islands

The same questions on land, timed once each, so the first rows differ a little from the table above. An island is all
the polygons that links join. A goal on another island was searched for with 1,024 nodes, to get as near as it can.

| | nodes | islands | mean | p99 | worst | lost |
|---|---|---|---|---|---|---|
| small | 2,048 | no | 128 µs | 304 µs | 0.38 ms | 489 |
| | 8,192 | no | 305 µs | 1,617 µs | 2.27 ms | 97 |
| | 8,192 | yes | 185 µs | 1,175 µs | 1.46 ms | 97 |
| person | 2,048 | no | 126 µs | 295 µs | 0.35 ms | 400 |
| | 8,192 | no | 294 µs | 1,793 µs | 2.10 ms | 0 |
| | 8,192 | yes | 96 µs | 487 µs | 1.46 ms | 0 |
| large | 2,048 | no | 95 µs | 280 µs | 0.32 ms | 892 |
| | 8,192 | no | 206 µs | 952 µs | 1.06 ms | 0 |
| | 8,192 | yes | 84 µs | 662 µs | 0.99 ms | 0 |

- **Islands pay for the nodes in the mean, not in the worst.** The worst is a far goal that is found.
- **The small size joins more that the voxels do not**: 2,649 of its paths at 8,192 nodes, where it had 1,284.
- **Numbering a block's islands took at most 0.9 ms.** 512 nodes for a goal out of reach was no clear gain over 1,024.
- **A person stops 208 units from a goal out of reach**, by the mean, against 194 today.

## What made it fast

- **The search runs over Recast's regions**, not its polygons: a person's search in a room settles 92 ways, where it
  settled 474 openings.
- **A region's cells form one tree, grown from its widest cell.** Climbing it says which part of the region a body
  stands in, which took a flood over the cells.
- **The ways are joined widest first into one tree a room**, which says at once whether a body gets from one to another.
  It is made anew when a tile changes, in at most 0.9 ms on land and 0.1 ms in a room.
- **A tile's floor lies in flat layers of 128 by 128 cells**, so a line steps to its neighbour without a lookup, and
  passes over cells that a far wall vouches for.

## What it costs

| | Detour, one size | one mesh, one height |
|---|---|---|
| in memory, 150 rooms | 12 to 28 MiB | 1,690 to 2,160 MiB |
| in memory, a block of land on average | 2 to 4 MiB | 222 to 309 MiB |
| packed with LZ4, 150 rooms | 6 to 14 MiB | 64 to 85 MiB |
| packed with LZ4, four blocks of land | 5 to 7 MiB | 44 to 59 MiB |

The trial spends 8 bytes on each place of a layer, empty ones included. About half of that looks possible and was not
tried.

## One mesh is still one a height

- **A tile cannot hold every height cheaply.** Over one floor, the distance to a wall is the same for 81% of cells
  between heights 9 and 20, and for 70% between 9 and 29. 79% of tiles need a full row for each of the three heights.
- **A room holds almost as many heights as sizes.** Over 74 interiors of vanilla's tour, a room was asked for 1.62 sizes
  on average, of 1.51 heights. The 22 sizes have 15 heights.
- **Water moves with the height too**, as a walker swims at a depth set by it.

## Not tried

A height worked out in play from each cell's headroom, more nodes in rooms, walkers kept out of water or doors, the
costs of areas, doors and pathgrid links, a tile changed in play, the Morrowind Fullrest Repack, a handheld.
