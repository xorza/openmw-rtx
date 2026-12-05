# Open issues

- **A navigator's tile made over an object where a script left it before its cell was entered is stored under that
  pose**: a cell left and entered again, or a save loaded, adds a gondola as the `Float` script last turned it, and a
  tile made before the script's next turn is filed under a key no other load asks. Read in the code
  (`MWWorld::Scene::addObject`, `World::rotateObject`), not measured.
