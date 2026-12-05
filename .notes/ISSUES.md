# Open issues

- **A crossing holds the desk's frame 60 to 90 ms over the navigator's tile store as the flights have filled it**
  (`AsyncNavMeshUpdater::waitUntilJobsDoneForNotPresentTiles`, `NavMeshTileStore`): over the store of 2.4 GiB and
  585,000 files, vanilla's legs 11 and 12 each have one frame of 45 to 269 ms led by `update`, 60 to 92 on all but
  the first, on every flight since 2026-12-05 05:00 UTC and on none before it, at one commit. Under `perf` the
  frame thread waits there while the navigator's worker builds tiles in `processInitialJob`, which are the tiles
  never kept. Over an empty store flown three times the same legs' worst frame is 34 and 26 ms on the second and
  third flight, and over that store's content store with the full tile store linked in, 61 to 81 ms again. A leg
  asks 12,400 tiles over the full store and 3,800, 4,600 and 5,400 over the new one, flight after flight, which
  hands the store 750 tiles more on each.
