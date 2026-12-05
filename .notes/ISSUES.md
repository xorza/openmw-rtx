# Open issues

- **A door a Lua script teleports is told to the navigator as placed**: `teleport` in
  `apps/openmw/mwlua/objectbindings.cpp` writes the door's new pose over its cell reference's, so
  `MWWorld::Scene::addObject` reads the door as standing where the content placed it, and a tile made over it is
  stored. Read in the code, not measured.
