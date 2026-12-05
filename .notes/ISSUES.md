# Open issues

- **A door a Lua script teleports is told to the navigator as placed**: `teleport` in
  `apps/openmw/mwlua/objectbindings.cpp` writes the door's new pose over its cell reference's, so
  `MWWorld::Scene::addObject` reads the door as standing where the content placed it, and a tile made over it is
  stored. Read in the code, not measured.
- **A run on Windows does not record that its session is a Remote Desktop one**: `tour.jsonl` and the report name
  the card and the driver and nothing of the session, so six flights of the AMD iGPU flown in a remote session read
  as the machine's own until its sessions were asked by hand.
- **An object a script scaled is told to the navigator as placed**: `MWWorld::getNavigatorPlacement` reads a
  reference's pose against its cell reference's and not its scale, which the cell reference alone holds, so a tile
  made over an object `SetScale` resized is stored. Read in the code, not measured.
