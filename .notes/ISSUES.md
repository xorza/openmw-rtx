# Open issues

- **A view's slots stand among the world's and move at no hand-over but their own**: on the handheld's PBR tour a
  view's scene of 37 textures and 21 meshes held a slot in 7 of the 11 chunks cut into small slabs and in 4 medium
  chunks, none of which the world's hand-over may drain, for the whole flight.

- **A medium class holds a chunk for a handful of textures**: on the handheld's PBR tour fifteen medium classes each
  held one 64 MiB chunk for 2 to 30 textures (2 of 34 slots, 3 of 21, 4 of 51, 7 of 78), some 800 MiB free inside
  4 GiB of medium chunks under a cap the content filled.

- **The measuring window is told that a frame is whole and that its stop is played, and the first already counts the
  second**: `Measurer` hands it `mPlayed || whole` for every frame, so the window's own test of a played stop at a
  stall (`MeasureWindow::take`) is reached by no run, and only by `RtxMeasureWindowTest`, which drives a played
  window with frames that are not whole.
