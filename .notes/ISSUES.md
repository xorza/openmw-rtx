# Open issues

- **The wizard writes where an installer's cabinet names** (upstream's): `Wizard::UnshieldWorker::extractFile`
  (`apps/wizard/unshield/unshieldworker.cpp`) joins the cabinet's directory and file names to the destination as they
  stand, so a name holding `..` makes folders and writes files outside it.
- **The set's clang-tidy builds on Windows one character inside the path limit**: from the folder CI checks the tree out
  to, the longest path its build writes (`ConfusableTable`'s version resource) is 259 characters, and the resource
  compiler refuses one past 260 (RC1109). From a clone three characters deeper the port fails.
- **A GPU test of the fog's lamps failed once and never again**:
  `RtxVisibilityTest.aLampBehindTheWallTheEyeMeetsAddsNothingToTheAirASeenLampLights`, in one gate on a high-end NVIDIA
  laptop GPU, with the fog's ray passes as dispatches. The lamp behind the wall lit the air as if no wall stood there in
  all four looks that held it (255 for 0, 255 for 0, 111 for 106, 255 for 106), and the two looks without it were right.
  The shard compiled 111 of its 116 kernels in that run. It passed 120 times warm with four processes at once, 34 times
  from empty caches, four times in the same order, and in ten rounds of the whole test step from empty caches. Neither a
  wrong compile of the driver's (`docs/research/2026-12-25-nvidia-one-wrong-compile.md`) nor a fault of the dispatches
  is shown or ruled out.
