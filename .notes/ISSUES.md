# Open issues

- **`window mode = 0` (fullscreen) draws too few pixels on a scaled Wayland display.** On a 2560×1440 display at a scale
  of 1.5 the game draws 1707×960, the display's size in points, and the desktop stretches it. Borderless fullscreen on
  the same display draws 2561×1440. Seen under KWin.
- **The HUD is switched on behind the loading screen while a start into a new game loads its first cell.** The splash
  picture covers it, so it can show only with content that has no splash pictures. The step leaves the loading screen's
  mode for the sake of `MenuMode` (`Engine::startNewGame`), and the load inside it does not enter it again
  (`LoadingScreen::loadingOn`).
