# Open issues

- **An actor's drawn path outlives its walk.** With `tap` on, `ActorsPaths` keeps a copy an actor. `AiPackage::pathTo`
  returns ahead of `updateActorPath` when no path is found, and a package that is removed or stops walking calls no
  `removeActorPath`, so the old line stays until the actor walks again, dies or is unloaded.
- **A tile's mesh can stay stale.** `TileCachedRecastMeshManager::getMesh` builds outside the lock and then puts its
  result over the cache entry. A change taken in between had raised that entry's version, and the raise is lost.
- **A path that exists can be missed on land.** Detour's search stops at `max nav mesh query nodes`, 2,048, and returns
  a partial path. Of 12,000 questions over four blocks of land, a person's search missed 400 paths and a large
  creature's 892.
- **A very wide creature's tiles do not join.** The border round a tile is 16 voxels and `isSupportedAgentBounds` takes
  a radius up to 254, so erosion from the field's edge reaches into the tile.
- **Cosmetic: the main menu's version text is cut at a larger font.** At `font size = 18` its second line
  reads "d on OpenMW 0.53.0 (c11b70f2e8)", its first letters gone; at 15 it is whole. `VersionText` in
  `openmw_mainmenu.layout` is 280 units wide whatever the font. Seen in 26.12.7 on Windows, at a scaling factor of 1.2.
- **`shot --hud` writes a picture without the HUD.** The help says the option draws the bars, the compass and the cell's
  name over the picture. `PresentTarget::recordRead` reads the picture under the interface, and the interface is drawn
  into another image, so no picture read back holds any of it.
