# Open issues

- **The measuring window is told that a frame is whole and that its stop is played, and the first already counts the
  second**: `Measurer` hands it `mPlayed || whole` for every frame, so the window's own test of a played stop at a
  stall (`MeasureWindow::take`) is reached by no run, and only by `RtxMeasureWindowTest`, which drives a played
  window with frames that are not whole.
