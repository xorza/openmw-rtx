# Open issues

- `components-tests` links static Qt's version 1 of `wp_image_description_v1_interface` ahead of SDL's version 2, so
  SDL's Wayland driver aborts in `SDL_Init` there under a compositor that offers version 2, as KWin 6.8 does. The game
  and the launcher link SDL's.
- `RtxVisibilityTest.aShellIsDimmedByTheAirTheVolumeSaysIsInFrontOfIt` reads a shell as black on every run while a wrong
  compiled pipeline of `spritecomposite.rgen` stands in the driver's shader cache or the GPU tests' pipeline cache
  (`rtx-test-pipeline-cache`). Each cache fills the other, so emptying one keeps the failure; with both empty the same
  modules pass. Seen on an NVIDIA driver, with a module that differs from a passing one in its ids alone.
