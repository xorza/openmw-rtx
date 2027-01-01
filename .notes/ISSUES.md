# Open issues

- **`window mode = 0` (fullscreen) draws too few pixels on a scaled Wayland display.** On a 2560×1440 display at a scale
  of 1.5 the game draws 1707×960, the display's size in points, and the desktop stretches it. Borderless fullscreen on
  the same display draws 2561×1440. Seen under KWin.
