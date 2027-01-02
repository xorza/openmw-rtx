# The navigator's tiles and the caches' budget — 2026-12-03

What the navigator's kept tiles cost the caches' one budget, and what two changes made of it: a tile filed under the
tile store's key, and tiles that yield first. Over whole tours at `54f89a32f1` the tiles were 69 to 71% of what the
caches held, while 6.6 to 8.3% of the asks found one. At `95498776aa`, the desk for the counts and the handheld for the
tours, one flight a row.

## What a kept tile is

- **Over half of a tile was its key**, a copy of the triangles, heights and water it was made from (`RecastMeshData`):
  55% on vanilla and 61% on the Repack. The tile store names the same tile by a 128-bit digest
  (`NavMeshTileStore::keyOf`).
- **A tile the cache does not hold is a read**, 15 µs of the store reader's thread and never a frame's. Of 43,563 asks
  over two of the Repack's land legs, 2,286 were found and 37,546 read.
- **A tile that changes while cells load was made again by Recast**, 3,700 of them at 5.9 ms of the worker each, and
  kept nowhere.
- **A tile let go went by the same stamp as a model**, though a model costs far more to bring back. On the handheld's
  Repack tour, whose budget fell to 2,284 MiB, the land's tiles stayed through the rooms while some 12,600 models were
  loaded a second time.

## The handheld's Repack tour

| | mesh as key | digest as key | digest, tiles first | navigator off |
|---|---|---|---|---|
| models, templates, shapes and animations loaded again | 13,830 | 8,901 | 0 | 0 |
| the first of them by stop | 36 | 80 | never | never |
| models held at the end, MiB | 1616 | 1725 | 2048 | 2047 |
| tiles held at the end, MiB | 1422 | 797 | 130 | — |
| anonymous memory at the end, MiB | 9100 | 8217 | 8244 | 6984 |
| the heap's free memory at the most, MiB | 1929 | 1125 | 1296 | 129 |
| read from storage, MiB | 21883 | 15381 | 13493 | 8842 |
| swapped out, in, MiB | 2739, 531 | 2688, 1071 | 2192, 766 | 1306, 146 |
| stalled on storage, on memory, s | 107.7, 11.7 | 72.1, 12.2 | 62.5, 6.4 | 43.4, 4.1 |
| land: median and p99 of a leg, ms | 27.31, 104.29 | 27.14, 99.84 | 27.06, 100.25 | 27.00, 96.05 |
| rooms: median and p99 of a leg, ms | 16.32, 21.41 | 15.96, 21.97 | 16.00, 21.51 | 15.60, 21.60 |
| processor time, s | 4205 | 4145 | 4133 | 2651 |

- **The digest makes a tile a third of what it was**, 2.7 to 3.1 KiB, and answers as many asks. It does not end the
  models loaded again, since one order by use keeps more of the smaller tiles.
- **With the tiles first every model of the tour is held**, as with the navigator off, and the tiles answer as many
  asks, 7.4% against 7.5%: what a flight revisits it revisits soon.
- **The frames do not move in any column**: the handheld's frame is its card's.
- **The heap's free memory is what evicted tiles left** between allocations that live on.

A hash table in place of the cache's tree finds a tile in 20 to 76 ns for 55 to 236. **The tree is kept**: a table
rehashes under the lock a frame's look for room takes, and two legs' 43,000 asks are 10 ms of lookups in either.

## Elsewhere

- Upstream holds the tiles to a fixed 256 MiB
  ([its settings](https://openmw.readthedocs.io/en/openmw-0.46.0/reference/modding/settings/navigator.html)); this fork
  gave that up for the one budget (`docs/memory.md`).
- Unreal's invokers keep nothing of a tile past the removal radius
  ([Epic](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-navigation-invokers-in-unreal-engine)).
- A cache whose entries cost unlike amounts to bring back orders them by cost over size
  ([GreedyDual-Size](https://www.usenix.org/conference/usits-97/cost-aware-www-proxy-caching-algorithms)), and Unreal's
  streamer drops mips by a retention priority
  ([Epic](https://dev.epicgames.com/documentation/en-us/unreal-engine/texture-streaming-overview-for-unreal-engine)).

## Not measured

- The tiles alone: the tour with the navigator off also drops the worker and the meshes it reads.
- A tour flown twice on one build, and a player's pace, whose walk back would find more tiles.
