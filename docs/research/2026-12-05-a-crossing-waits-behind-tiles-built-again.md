# A crossing waits behind tiles built again — 2026-12-05

Why a crossing's frame on the desk grew from 20 to 27 ms to 60 to 92 as the navigator's tile store filled
(`2026-12-05-three-machines-and-a-texture-with-no-want.md`). Vanilla's legs 11 and 12 alone
(`./omw release tour --every=1 --legs=11,12`) on the desk at `712b9f91c9`, under a trace that was not committed:
every job the navigator's worker took with its kind and where it ended, every read of the store, every wait of the
frame thread with the tiles it waited for, and every telling that marked a tile changed.

## What the frame waits for and what the worker does meanwhile

- **The flight crosses a cell every 100 ms and the frame waits at three crossings of 91**: the game waits after a
  cell's load for every tile within five of the player that is not in the mesh yet
  (`AsyncNavMeshUpdater::waitUntilJobsDoneForNotPresentTiles`), and at that pace 3 to 21 are not, at those three.
- **The tiles waited for cost a millisecond together**: 21 tiles asked of the store and laid in the mesh took the
  worker 0.7 ms and the store's reader 0.3 ms of a wait of 83.3 ms.
- **The rest of the wait is tiles built again that nothing waits for**: 12 builds of 5.5 to 10.2 ms each, 82.2 ms of
  that wait, and 8 builds for 58.1 ms of the other's 60.9. Each is a tile already in the mesh that changed, as near
  the player as the tiles waited for, and the worker takes the nearest job whatever it is.

## Where the builds come from

- **A tile at a cell's edge is made twice at every crossing**: a column of cells arrives, its edge tiles are asked
  as new and read from the store under the key of half their inputs, the cells on one side; at the next crossing
  the next column's heightfield, water and objects mark the same tiles changed, and each is built from nothing.
  Tile `-104,175`: read from the store 11 tiles ahead of the player, marked by the next column's `addHeightfield`,
  `addWater` and `addObject` 21 ms later, built in 10 ms two tiles from the player.
- **A tile that changed is neither asked of the store nor written** (`processInitialJob`, upstream's rule for its
  database, kept beside `RecastMesh::holdsMoved`), so the whole tile is built again at that crossing on every
  flight: 1,123 to 1,148 builds over the two legs, 6.0 s of the worker's 7.6 s busy in 9.6 s of flight. None of
  them held an object that had moved.
- **A fuller store brings the worker to the edge sooner**: over a young store the worker is still building nearer
  tiles when the next column arrives, and the edge tile is first asked with all its inputs, as new, and stored.
  Over a full one every nearer tile is a read, the edge is reached between two crossings with half its inputs, and
  the arrival that follows is a change. A leg read 2,800 to 4,100 tiles over a store two flights old and 9,100 to
  12,500 over the full one.

## With a changed tile asked of the store and written

A tile kept unless it holds what moved, however the job came by it, which is the rule `docs/architecture.md` has
since ("Every other tile is kept, one that changed after it was first made too"), flown here before it was written
in. Over a copy of the full store, the same two legs three times, then vanilla's whole tour three times.

| | builds of a changed tile | builds after a store miss | the worker busy, s | waits | leg 11's worst frame, ms | leg 12's |
|---|---|---|---|---|---|---|
| as it is, twice | 1148, 1123 | 65, 49 | 7.6 | 4, 2 of 20 to 61 ms | 61.4, 82.1 | 68.3, 68.5 |
| the rule's first flight | 0 | 1060 | 5.7 | none | 24.0 | 21.8 |
| its second | 0 | 758 | | none | 25.8 | under 21.0 |
| its third | 0 | 575 | 3.8 | none | 25.0 | under 19.7 |

| vanilla's whole tour | land, median and p99, ms | worst frame, ms | frames led by `update` over three medians | tiles handed to the store |
|---|---|---|---|---|
| as it is, the lane's two flights | 1.93, 15.02; 1.98, 14.80 | 92.2, 92.2 | 137, 141 | 741, 602 |
| the rule's first flight | 1.88, 13.37 | 134.6 | 91 | 6074 |
| its second | 1.92, 13.99 | 33.1 | 129 | 4162 |
| its third | 1.88, 13.38 | 29.0 | 93 | 2385 |

- **The rule's first flight builds what the later ones read**, and three of its frames at a crossing are 99 to
  135 ms.
- **Written in and flown over the store itself**, three whole tours: the worst frame 29.9, 97.6 and 31.8 ms, the
  land 1.89 and 13.89, 1.91 and 14.03, and 1.87 and 13.50 ms, and 6,923, 4,710 and 2,708 tiles handed to the store.
  The second flight's 97.6 ms is one crossing of leg 4, led by `update` and not traced.
- **What marks a tile changed**, over the two legs: a cell's heightfield, water and objects added or removed, the
  range of tiles kept moving with the player, and a path grid's connections, which are no part of what is stored.
  A script's change of a water level is not told to the navigator.
