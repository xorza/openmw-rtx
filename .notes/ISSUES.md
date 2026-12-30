# Open issues

All of these were found by reading the code; none has a failing test yet.

- **A stuck actor always dodges the same way.** `ObstacleCheck::update` (`apps/openmw/mwmechanics/obstacle.cpp`) looks
  for the next evade direction into a local index and never stores it, so `mEvadeDirectionIndex` keeps the value the
  constructor gave it. Upstream's code, since `b4868c6094`.
- **An object loses its avoid area when it first moves.** `NavigatorImpl::updateObject` calls `updateAvoidShapeId` with
  the id already kept, and `updateId` removes the object of the id it held, which is the same one. Avoid ids are also
  kept in the map of water ids.
- **A tile's mesh can stay stale.** `TileCachedRecastMeshManager::getMesh` builds outside the lock and then puts its
  result over the cache entry. A change taken in between had raised that entry's version, and the raise is lost.
- **A path query waits while a tile is made.** `navMeshCacheItem.lock()->updateTile(…, makeNavMeshTileData(…))` in
  `asyncnavmeshupdater.cpp`, twice: the lock is taken before the arguments are evaluated, so Detour's build runs under
  it.
- **A tile of more polygons than the mesh allows is lost silently.** `NavMeshCacheItem::updateTile` counts
  `DT_OUT_OF_MEMORY` alone as a failure, and Detour refuses such a tile with `DT_INVALID_PARAM`.
- **A very wide creature's tiles do not join.** The border round a tile is 16 voxels and `isSupportedAgentBounds` takes
  a radius up to 254, so erosion from the field's edge reaches into the tile.
- **`endTolerance` is read in the navmesh's units.** `findSmoothPath` is handed it unconverted, where every other length
  is converted, so 1 means 34 of the game's units in combat, pursuit and Lua.
