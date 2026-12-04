# Open issues

- **A scene template states 82% of what its load holds** (`Resource::templateBytes`), at the Repack's first stop
  227.3 MiB for 278.0. Not in it: the two pose geometries of a skinned drawable, 21.3 MiB, which
  `SceneUtil::RigGeometry` shows through no interface; the lists OpenSceneGraph keeps a graphics context each in a
  drawable, a buffer object and a texture, 11 MiB; particles, 2.6 MiB.
- **The keys of an animation read off a model's template are in no cache's bytes**: `KeyframeManager::load` states
  none for one (a COLLADA model's, through osgAnimation), and the template's count holds its animation manager's
  block and none of its channels.
- **A NIF file's key lists are counted at their bytes in the file** (`NifFileManager::get`), a rotation key's 20 for
  the 104 it takes in memory, and in the file's entry alone: the model's template shares them through its
  controllers and holds them when the NIF cache lets the file go.
