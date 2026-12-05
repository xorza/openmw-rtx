# Open issues

- **Far from the world's origin the game's eye moves on a float's grid.** The player's place is held in floats
  (`ESM::Position`), which step by 0.0625 units past 524,288: an eye moving 0.0833 units a frame at x −966,934 moves
  0.0625, 0.125 and 0.0625, and the harness's flights move the same body (`CameraDriver::moveBodyTo`). Measured in
  `docs/research/2026-12-05-a-far-land-on-a-float-grid.md`.
