# Open issues

- **The handheld's PBR tour outruns 18 cells**: `tour --every=1 --expected=pbr` at `0b78a2c8a4` (rtx-v26.11.9) on the
  handheld reports 18 `outrun` faults, cells that never stood whole while the player was in their column: 12 first at
  leg 11 (`land--26,15`, frame 1963) and 6 at leg 12 (`land-15,18`, frame 2004). The desk's PBR tour at the same
  commit has none. Legs 1-12 flown with `--every=1` twice at 26.11.9 and twice at 26.11.7: 9 outruns at leg 3 in one
  26.11.9 flight, none in the other three. Over legs 2-12 of every flight at either commit the content holds its cap
  (5088 MiB), 333-376 drains are given up and 174-203 meshes go missing, and the placing hand-over waits out its 10 s
  on some legs.

- **OpenSceneGraph's DDS reader refuses a DX10 file of BC1, BC2, BC3, `BC7_TYPELESS` or eight-bit RGBA or BGRA**
  (DXGI 27-29, 70-78, 87-88, 90-93, 97; OpenMW/osg at `e568aace`, `ReaderWriterDDS.cpp`): its DX10 switch has no case for
  them and returns no image, so both renderers draw the warning texture for such a file.

- **`components/platform/filestdio.cpp` is built by no target**: it defines `Platform::File::read`, `seek` and
  `tell`, which `file.hpp` no longer declares, and no `readAt`.

- **A model's file hash is plumbing with nothing in it**: `Nif::NIFFile::mHash` is never written, so
  `Resource::BulletShape::mFileHash` of a NIF and its root's `fileHash` user value are empty, and
  `bulletobjecttool` and `navmeshtool` log an empty `fileHash=`. `Resource::load` in
  `components/resource/scenemanager.cpp` still reads a COLLADA or OSG model whole for the same hash
  (`Files::getHash`), which no code compares.

- **At a reach of thirty cells the island crossing's ground does not stand whole**: `check --views=island-crossing
  --distant-cells=30` fails `ground-stands` with 2,747 cells of ground standing against 2,949 in the reach; at the
  default ten, 357 of 357.

- **What the frame gives back to the cell reader is appended under the supply's monitor, and the list grows there
  when the reader lags**: `CellSupply::publish` appends the frame's `CellReturns` to `mReturned`, whose room is the
  most the reader ever left untaken, so a reader stalled past a second publish makes the frame's thread allocate
  inside the lock. Seen with the reader held by a debugger over a warm crossing, in `CellReturns::take`.
