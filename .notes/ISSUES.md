# Open issues

- `components-tests` links static Qt's version 1 of `wp_image_description_v1_interface` ahead of SDL's version 2, so
  SDL's Wayland driver aborts in `SDL_Init` there under a compositor that offers version 2, as KWin 6.8 does. The game
  and the launcher link SDL's.
