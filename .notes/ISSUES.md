# Open issues

- **At a stop's end the harness walks the game's tables while scripts run.** `Session::endStop` runs inside the draw,
  beside the script thread. It counts the cell stores, asks the registry for references (`statics-not-doubled`,
  `gates-agree`) and places a figure for a picture (`StopWriter`). A script that looks up a cell nobody asked for yet
  adds to the same tables. ThreadSanitizer reports the count, under a global script that calls `world.getExteriorCell`
  for new cells each frame; the game's own scripts do not meet it.
- **SDL's controller thread races at the game's end under ThreadSanitizer**: `stop_event_thread` in SDL's own
  `hidapi/libusb/hid.c`, from `SDL_Quit`. Seen in some runs and not in others.

## Decide

- **Where should a stop's end run, so that no script runs beside it?** Today it is called from the renderer's draw,
  where the script thread works. Only the engine knows when that thread is done.
  - **A call to the host after the scripts are done** (`EngineHost::afterFrame`, from `Engine::frame` behind
    `finishUpdate`) *(my pick)*. The session then ends its stop where the world is the calling thread's alone, as
    `beforeFrame` already is. Costs one line more in upstream's `engine.cpp`, and the renderer has to keep the frame's
    report and let pictures be drawn there.
  - **The stop ends in the next frame's `beforeFrame`.** No upstream line. But the clock has by then moved on, and the
    renderer has to keep the report just the same.
  - **Leave it.** No content known meets it; a script that does can crash a measured run at a stop's end.
