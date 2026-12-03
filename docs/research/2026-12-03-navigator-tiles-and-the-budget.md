# The navigator's tiles and the caches' budget — 2026-12-03

What the navigator's tile cache holds, what an ask it does not answer costs, and what the handheld's Repack tour
takes with the navigator off, after `2026-12-03-tours-of-three-machines.md` found the tiles at 69 to 71% of what the
caches hold. At `95498776aa` with the caches' line naming what the store answered and what it was handed; the desk
for the counts and the profile, the handheld for the tour.

## What a kept tile is

`NavMeshTilesCache::Item` holds the tile Recast made and, as its key, a copy of everything the tile was made from
(`RecastMeshData`): the triangles, the heights, the water. A probe in `NavMeshTilesCache::set`, not kept, over a
tour's first four legs on the desk:

| content | tiles set | key, KiB a tile | tile, KiB a tile | key's share | of the key: triangles, heights |
|---|---|---|---|---|---|
| vanilla | 28672 | 2.62 | 2.13 | 55% | 75%, 16% |
| Repack | 24576 | 3.91 | 2.52 | 61% | 84%, 10% |

Over a whole tour a tile is 5.4 KiB on vanilla and 10.7 KiB on the Repack, whose towns come later. The tile store
names the same tile by a 128-bit digest of the same input (`NavMeshTileStore::keyOf`) and holds 695,239 tiles of the
three contents in 1,206 MiB, 1.7 KiB a file.

## What an ask comes to

The Repack's land legs 40 and 43 on the desk, with the store standing from the tours before:

| of 43,563 asks | tiles | what it costs |
|---|---|---|
| found in the cache | 2286 | a lookup |
| read from the store | 37546 | 15 µs of the store reader's thread a tile |
| made and handed to the store, new to it | 31 | |
| neither: made by Recast and kept nowhere | 3700 | 5.9 ms of the worker a tile |

- **A tile the cache does not hold is a read**, on the navigator's own threads and never on a frame's. The same
  two legs flown again put 50 files in the store of 43,534 asks: a tile's key is the same from one flight to the
  next.
- **A tile that changes while cells load is made again by Recast**, with no ask of the store and none of the cache
  after it (`ChangeType::update`, as upstream). Under the profile of those legs
  (`2026-12-03-tours-of-three-machines.md`) the updater is 28.9% of the process's samples, 27.6 s of processor over
  50.9 s, 21.9 s of it in `prepareNavMeshTileData` and 4.7 s building the meshes it reads; the store's reader is
  0.6 s. The counts are of another flight of the same legs than the profile.
- **The last row is the changed tiles, all but a fiftieth.** A flight of the same legs with the log at its debug
  level counts the jobs by kind: of 42,824 asks 1,896 found, 37,502 sent to the store's reader, and 3,426 made for
  a change to a standing tile, by 4,402 such jobs. Of the 37,502 the store answered 37,403, 18 were made and handed
  to it, and 57 came to no mesh; 18 of the changed came to none either.
- **A tile that comes to no mesh is made again at every ask**: neither the cache nor the store keeps that answer.
  75 of two legs' asks.
- **The desk's leg 40 with the navigator off** spends 33.2 s of processor against 47.4, over 26.4 and 27.3 s; its
  frames are 4.3 ms at the median and 28.9 at the p99 against 4.5 and 29.4, one leg each.

## The order they go in

A tile is stamped when the mesh lets go of it (`releaseItem`), and the budget lets go of the oldest stamp of any
cache. A tile the flight left behind and a model whose cell unloaded at the same moment go together, whatever each
costs to bring back. The handheld's Repack tour, MiB:

| stop | budget | held | tiles | models | models loaded again so far |
|---|---|---|---|---|---|
| 30 | 4099 | 3194 | 2028 | 1135 | 0 |
| 36 | 3743 | 3342 | 2225 | 1117 | 50 |
| 50 | 3391 | 3200 | 2244 | 956 | 969 |
| 80 | 3375 | 3064 | 2034 | 1029 | 1449 |
| 100 | 2284 | 2267 | 1042 | 1224 | 6812 |
| 155 | 3775 | 3039 | 1422 | 1616 | 13830 |

Models are the model files, the scene templates, the collision shapes and the animations together. The land legs
end at stop 55: in the rooms after them the tiles kept are the land's, 133,000 to 291,000 of them with 8 to 714 in
use, while 12,600 models are loaded a second time. Every model the tour loads holds 2,054 MiB on the desk, which
evicts none, and the handheld's budget is 2,284 MiB at its least.

## The handheld's Repack tour with the navigator off

`[Navigator] enable = false` from a second configuration folder, the tour otherwise as flown that day: what the
tiles, the worker and the meshes it reads take together, and so the most any change to the tiles alone can give.

| over the tour | navigator on | off |
|---|---|---|
| land: median and p99 of a leg, ms | 27.31, 104.29 | 27.00, 96.05 |
| rooms: median and p99 of a leg, ms | 16.32, 21.41 | 15.60, 21.60 |
| the update row's p99, land and rooms, ms | 79.62, 10.11 | 74.04, 7.12 |
| processors kept busy, land and rooms | 1.37, 0.98 | 0.83, 0.83 |
| processor time, s | 4205 | 2651 |
| anonymous memory at the end, MiB | 9100 | 6984 |
| of it not resident at the most, MiB | 2288 | 1266 |
| the heap's free memory at the most, at the end, MiB | 1929, 1311 | 129, 85 |
| the caches' budget at its least, MiB | 2284 | 2630 |
| models held at the end, MiB | 1616 | 2047 |
| loaded again: model files, templates, shapes, animations | 4996, 4378, 4339, 117 | 0, 0, 0, 0 |
| page faults, of them waiting on storage | 14.45 M, 133294 | 6.18 M, 33108 |
| read from storage, MiB | 21883 | 8842 |
| swapped out, in, from the first place's end, MiB | 2739, 531 | 1306, 146 |
| tasks stalled on storage, on memory, from the first place's end, s | 107.7, 11.7 | 43.4, 4.1 |
| reads of the system's memory over 30 ms, the slowest, ms | 36 stops, 86.0 | none, 24.9 |

- **No model is loaded again**: all of them fit the budget once the tiles are out of it.
- **The heap's free memory is the tiles'**: 1,929 MiB free at the most with them, 129 without. What the tour's note
  counted as a fifth of the heap free and not given back is what evicted tiles left between what stayed.
- **The frames hardly move.** The handheld's frame is its card's; the navigator's half a processor on land and its
  2.1 GiB are processor time, memory and storage, and 8% of the land's p99.
- **The machine is still short of memory without it**: 1,306 MiB swapped out and 43 s stalled on storage.
- The worst frame of this tour is the interface's, 733 ms on its fourth leg, where the tour with the navigator on had
  the interface's 286 ms of 498 on its third.

## With the tile filed under the store's key

The cache keyed on `NavMeshTileStore::keyOf`'s digest, the mesh's copy gone (`docs/architecture.md`). The desk's
Repack legs 40 and 43, and the handheld's Repack tour, each flown once before and once after.

| the desk's two legs | mesh as key | digest as key |
|---|---|---|
| tiles held at the end, MiB, in how many | 334.3, 37518 | 99.3, 37471 |
| a tile, KiB | 9.1 | 2.7 |
| found of asks | 2318 of 43534 | 2317 of 43493 |
| anonymous memory at leg 43, MiB | 4422 | 4227 |
| leg 43: median and p99, ms | 4.89, 29.41 | 4.93, 30.32 |

| the handheld's tour | mesh as key | digest as key | navigator off |
|---|---|---|---|
| tiles at stop 30, MiB, in how many | 2028, 250759 | 762, 250745 | |
| tiles at the end, MiB, in how many | 1422, 150707 | 797, 297689 | |
| the stop a model is first loaded again by | 36 | 80 | never |
| loaded again: model files, templates, shapes, animations | 4996, 4378, 4339, 117 | 3277, 2740, 2802, 82 | 0, 0, 0, 0 |
| models held at the end, MiB | 1616 | 1725 | 2047 |
| the caches' budget at its least, MiB | 2284 | 2304 | 2630 |
| anonymous memory at the end, MiB | 9100 | 8217 | 6984 |
| the heap's free memory at the most, at the end, MiB | 1929, 1311 | 1125, 878 | 129, 85 |
| read from storage, MiB | 21883 | 15381 | 8842 |
| page faults, of them waiting on storage | 14.45 M, 133294 | 8.75 M, 266246 | 6.18 M, 33108 |
| swapped out, in, from the first place's end, MiB | 2739, 531 | 2688, 1071 | 1306, 146 |
| tasks stalled on storage, on memory, from the first place's end, s | 107.7, 11.7 | 72.1, 12.2 | 43.4, 4.1 |
| reads of the system's memory over 30 ms, the slowest, ms | 36 stops, 86.0 | 14 stops, 61.0 | none, 24.9 |
| land: median and p99 of a leg, ms | 27.31, 104.29 | 27.14, 99.84 | 27.00, 96.05 |
| rooms: median and p99 of a leg, ms | 16.32, 21.41 | 15.96, 21.97 | 15.60, 21.60 |
| processor time, s | 4205 | 4145 | 2651 |

- **A tile is a third of what it was**, 2.7 to 3.1 KiB, and the cache answers as many asks.
- **The models loaded again fall by a third and start 44 stops later, and do not end.** The same order keeps twice
  the tiles in the room the smaller ones left: at stop 100 the budget is 2,304 MiB, the tiles hold 842 of it in
  307,474, and the models 1,457 of the 2,054 they all come to.
- **The swap is the same, and more of it is read back**: 1,071 MiB in against 531, twice the faults that wait on
  storage. One tour each, and what moves a tour from one flight to the next was not measured.

The cache's own benchmark, the keys in a tree as upstream's stood and in a hash table, 1 to 64 MiB of tiles:

| | tree | hash table |
|---|---|---|
| a tile found, ns | 55 to 236 | 20 to 76 |
| a tile set past the budget, ns | 278 to 1049 | 147 to 426 |

The tree is kept: a table rehashes under the lock a frame's look for room takes, and two legs' 43,000 asks are
10 ms of lookups in either.

## With the tiles yielding first

A tile nothing uses goes before any other cache's entry past the budget (`Resource::EvictionTurn`,
`docs/architecture.md`), on the digest key. The handheld's Repack tour, one flight, beside the two before it:

| the handheld's tour | one order by use | tiles first | navigator off |
|---|---|---|---|
| loaded again: model files, templates, shapes, animations | 3277, 2740, 2802, 82 | 0, 0, 0, 0 | 0, 0, 0, 0 |
| models held at the end, MiB | 1725 | 2048 | 2047 |
| tiles at stop 100, MiB, in how many, under a budget of | 842, 307474, 2304 | 163, 83117, 2094 | |
| tiles at the end, MiB, in how many | 797, 297689 | 130, 60505 | |
| tiles found of asks | 48102 of 638842 | 47354 of 640351 | |
| tiles read from their store | 507519 | 509734 | |
| the caches' budget at its least, MiB | 2304 | 2094 | 2630 |
| anonymous memory at the end, MiB | 8217 | 8244 | 6984 |
| of it not resident at the most, MiB | 2153 | 1865 | 1266 |
| the heap's free memory at the most, at the end, MiB | 1125, 878 | 1296, 1198 | 129, 85 |
| read from storage, MiB | 15381 | 13493 | 8842 |
| page faults, of them waiting on storage | 8.75 M, 266246 | 10.58 M, 154474 | 6.18 M, 33108 |
| swapped out, in, from the first place's end, MiB | 2688, 1071 | 2192, 766 | 1306, 146 |
| tasks stalled on storage, on memory, from the first place's end, s | 72.1, 12.2 | 62.5, 6.4 | 43.4, 4.1 |
| reads of the system's memory over 30 ms, the slowest, ms | 14 stops, 61.0 | 29 stops, 73.8 | none, 24.9 |
| land: median and p99 of a leg, ms | 27.14, 99.84 | 27.06, 100.25 | 27.00, 96.05 |
| rooms: median and p99 of a leg, ms | 15.96, 21.97 | 16.00, 21.51 | 15.60, 21.60 |
| the update row's p99, land and rooms, ms | 77.36, 10.80 | 78.30, 9.98 | 74.04, 7.12 |
| places with a hitch led by the update | 125 | 117 | 119 |
| processor time, s | 4145 | 4133 | 2651 |

- **No model is loaded again**, and every model of the tour is held at its end, as with the navigator off.
- **The tiles answer as many asks**: 7.4% found against 7.5%, and 2,215 more reads of the store over the tour.
  What a flight revisits it revisits soon, while the tile is still used or lately let go.
- **The frames do not move**, the update row's p99 among them: an insertion past the budget lets go of tiles
  alone, some 370 a MiB, and no frame shows it.
- **The memory the process holds is the same**, and a fifth less of it goes to swap. The heap holds as much free:
  1,296 MiB at the most.
- The worst frame is the interface's again, 789 ms on the fourth leg, as with the navigator off.

## Elsewhere

- Upstream holds the tiles to a fixed 256 MiB of their own
  ([its settings](https://openmw.readthedocs.io/en/openmw-0.46.0/reference/modding/settings/navigator.html)), which
  this fork gave up for the one budget (`docs/architecture.md`).
- Unreal's navigation invokers discard a tile outside every invoker's removal radius
  ([Epic's page](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-navigation-invokers-in-unreal-engine)):
  nothing is kept of a tile that left.
- Detour's own tile cache keeps its tiles compressed and builds a mesh tile from them when asked
  ([`dtTileCacheCompressor`](https://recastnav.com/structdtTileCacheCompressor.html)).
- A cache whose entries cost unlike amounts to bring back orders them by cost over size where a plain
  least-recently-used order counts every byte alike: GreedyDual-Size
  ([Cao and Irani, 1997](https://www.usenix.org/conference/usits-97/cost-aware-www-proxy-caching-algorithms)),
  which Squid offers with a frequency term as
  [`heap GDSF`](https://www.squid-cache.org/Doc/config/cache_replacement_policy/).
- Unreal's texture streamer, past its pool, drops mips in the order of a retention priority, kinds of texture in
  turn ([Epic's overview](https://dev.epicgames.com/documentation/en-us/unreal-engine/texture-streaming-overview-for-unreal-engine)).

## Not measured

- The tiles alone: the tour with the navigator off also drops the worker and the meshes it reads.
- A tour flown twice on one build: each figure here is one flight.
- What a model loaded again costs in time, and on which thread: its count alone.
- How many of the tiles made again while cells load are the state the tile ends in, which a later ask reads from
  the store, and how many are states between.
- A player's pace: 5 to 7% of a flight's asks find a tile, and a walk back the way it came finds more.
