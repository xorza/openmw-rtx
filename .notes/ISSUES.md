# Open issues

- **A medium class holds a chunk for a handful of textures**: on the handheld's PBR tour fifteen medium classes each
  held one 64 MiB chunk for 2 to 30 textures (2 of 34 slots, 3 of 21, 4 of 51, 7 of 78), some 800 MiB free inside
  4 GiB of medium chunks under a cap the content filled.

- **The measuring window is told that a frame is whole and that its stop is played, and the first already counts the
  second**: `Measurer` hands it `mPlayed || whole` for every frame, so the window's own test of a played stop at a
  stall (`MeasureWindow::take`) is reached by no run, and only by `RtxMeasureWindowTest`, which drives a played
  window with frames that are not whole.
