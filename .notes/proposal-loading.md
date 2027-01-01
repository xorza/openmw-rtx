# Proposal: a start that shows its picture first, on one bar

A start into a new game fills one bar. The numbers are in
`docs/research/2027-01-01-what-a-start-and-a-crossing-wait-for.md`.

## One bar for the whole start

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

## Upstream's files

`engine.cpp` and `engine.hpp`, recorded in `UPSTREAM.md`.

## Decisions

- **The content files are still read early** *(user)*, on their own thread while the device is made. Nobody sees it, as
  the window is not up yet. Waiting for the first picture starts the Repack about 0.7 s later, and the picture comes no
  sooner.
- **Cell crossings stay as they are** *(user)*. No navmesh preloading: over 156 crossings the wait for it was 0 ms. No
  spreading of a cell's objects over frames either, a large change in upstream's `Scene`.
- **The null renderer is renamed, not moved out of RTX** *(user)*. A third renderer at the seam tests none of our code
  and makes the navmesh check about 3% faster.
- Refused: a bar that remembers where the last load ended, which cannot tell the next step of one wait from a new one.

## Changed

- **The window**: the renderer keeps no `mHeadless` of its own, as its `RunSetup` holds it.

## Order

1. **The bar.** `SequenceStackTest` already holds that a load inside a step moves the bar only within that step. That
   the new game is a step is read from the log (`Start: new game in … ms`), in a harness place and in a new game with
   its intro, which has to play and to skip on Escape. A start into a save and one into the menu stay as they are.

The window itself has to be looked at on a real desktop, and on Windows. When it stands, the decisions go to
`docs/architecture.md` ("Loading") and this file goes.
