# Proposal: a start that shows its picture first, on one bar

Three changes: the window comes up with its loading screen in it, a start into a new game fills one bar, and the null
renderer gets a name that says what it is. The numbers are in
`docs/research/2027-01-01-what-a-start-and-a-crossing-wait-for.md`.

## 1. The window comes up with its first picture

**Broken:** a window on the screen has a picture in it. `RtxWindow`'s constructor shows the window, and the device, the
upscaler and the interface are made after it, so it stands empty for 0.8 s.

```
today     window shown → device → interface → load: content, … → first picture
proposed  window made → device → interface → shown → first picture → load: content, …
```

```cpp
// MWRender::Renderer
/// Puts the window on the screen, at the size it has there. The caller draws a frame next. Nothing for a renderer
/// that showed its window already.
virtual void showWindow() {}

// MWRender::RtxWindow: always made hidden
RtxWindow(std::optional<SDL_WindowFlags> surface, std::optional<glm::ivec2> pixels);

/// Shows the window and waits for the size the desktop gives it, which is made `pixels` again where a run states them.
void show();

std::optional<glm::ivec2> mPixels;

// MWRender::RtxRenderer
void showWindow() override; // nothing where mHeadless; else show, presentIn(readSize()), apply
bool mHeadless;
```

`Engine::load` makes the two calls, once its loading screen is open and its stages are set, before the first step:

```cpp
mRenderer->showWindow();
screen.increaseProgress(0);
```

- **Shown first, then drawn.** On Wayland a window gets its role as it is shown, and a picture handed over before that
  is a protocol error. So there may be one empty frame.
- **The size is settled before the draw.** A desktop may give a window another size as it shows it, as a tiling one
  does. Left to the resize there is, the first picture would stand at the wrong size until the window had been still
  for 0.1 s.
- **The first draw is never skipped.** `LoadingScreen` draws nothing within one frame of its last draw, and it starts
  with a last draw at time zero. With a low frame-rate limit, the one draw this change rests on could be dropped.
  `mLastRenderTime` starts at minus infinity instead: nothing was drawn yet.

**The price:** nothing is on screen for about the first second, and a start that fails shows only its error.

## 2. One bar for the whole start

**Broken:** one wait has one bar. Within one load the bar never goes back, but a start into a new game is two loads: the
table ends at full, then the first cell opens a bar of its own. Every place the harness opens starts this way.

```
today     [ content … world ] 100%   [ first cell ] 0 → 100%
proposed  [ content … world | first cell ] 0 → 100%
```

```cpp
// Engine::load, beside the save's line
if (mSaveGameFile.empty() && mSkipMenu) {
    jobs.push_back(StartJob{ .mName = "new game", .mWeight = 2.f, .mRun = &Engine::startNewGame });
}

// Nothing where a quit was asked, as openSave
void Engine::startNewGame(Loading::Listener& screen);
```

After `load`, `Engine::go` opens the main menu, and nothing else: only where there is no save and the menu is not
skipped.

- **The intro video stays where it is**, at the end of `World::startNewGame`. Its layer covers the loading screen, and
  nothing is drawn between its end and the screen's.
- **A load the player asks for later keeps a bar of its own**: a door, a save, New Game in the menu.

## 3. `Rtx::NullRenderer` becomes `Rtx::NullBackend`

It stands in for the graphics card under the ray tracer, so CI, which has no card, runs our game-side code. The files
become `nullbackend.{hpp,cpp}`, its test and suite follow (`RtxNullBackendTest`), and so do the file names
`sourcerules.cpp` lists. `RtxBackend::Null` and `OPENMW_RTX_BACKEND=null` stay.

## Upstream's files

`engine.cpp`, `engine.hpp` and `mwgui/loadingscreen.hpp` (one initial value), recorded in `UPSTREAM.md`.

## Decisions

- **The content files are still read early** *(user)*, on their own thread while the device is made. Nobody sees it, as
  the window is not up yet. Waiting for the first picture starts the Repack about 0.7 s later, and the picture comes no
  sooner.
- **Cell crossings stay as they are** *(user)*. No navmesh preloading: over 156 crossings the wait for it was 0 ms. No
  spreading of a cell's objects over frames either, a large change in upstream's `Scene`.
- **The null renderer is renamed, not moved out of RTX** *(user)*. A third renderer at the seam tests none of our code
  and makes the navmesh check about 3% faster.
- **The window is shown by a call, not by the first frame that is drawn.** Showing it from inside the draw needs no new
  call, but the interface is laid out before that, for the size the window had while hidden.
- **The loading screen starts as one that drew nothing** *(user)*, an initial value in upstream's file. Refused: a wait
  in `Engine::load` until the draw is let through.
- **The harness's headless runs never show their window**, which the renderer decides, so the window has one way to be
  made.
- Refused: a plain picture before the device is up, as SDL's window surface
  [cannot share a window with Vulkan](https://wiki.libsdl.org/SDL3/SDL_GetWindowSurface); a splash window, one more that
  comes and goes; a bar that remembers where the last load ended, which cannot tell the next step of one wait from a new
  one. Bevy's [window example](https://github.com/bevyengine/bevy/blob/main/examples/window/window_settings.rs) hides
  its window until it can draw, for the same reason.

## Order

One commit each:

1. **The rename**, with no change in behavior.
2. **The window.** `RtxWindowTest`: a window made is hidden, one shown is not, and it has the run's pixels.
3. **The bar.** `SequenceStackTest` already holds that a load inside a step moves the bar only within that step. That
   the new game is a step is read from the log (`Start: new game in … ms`), in a harness place and in a new game with
   its intro, which has to play and to skip on Escape. A start into a save and one into the menu stay as they are.

The window itself has to be looked at on a real desktop, and on Windows. When all three stand, the decisions go to
`docs/architecture.md` ("Loading", "A null backend") and this file goes.
