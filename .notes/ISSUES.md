# Open issues

- **A tour's map loads every room a door leads into, and the game never lets a cell store go**: `readWorldMap`
  asks `World::findInteriorPosition` a place to stand in each, which loads the room's references. A Repack tour
  stands 7,251 cell stores and 1,038 MiB of their references loaded before its first stop, in every figure of the
  process's memory a tour states.

- **The keyframe cache counts a `.kf` file's bytes for the keys read from it** (`KeyframeManager::load`): after a
  Repack tour's first stop, with nothing evicted yet, the cache states 16.9 MiB held and the keys parsed from its
  files stand at 43.9 MiB of the heap.
