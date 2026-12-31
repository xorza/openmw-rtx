# Proposal: one loading screen, one bar

The user's ask: all of the start's work in one list, under one loading screen whose bar never starts over, and nothing
between the logo videos and the main menu.

## What happens today

Traced on 2026-12-31 with a debugger on the release build, every store warm.

| start | what the player sees |
|---|---|
| vanilla | company logo, loading screen, Morrowind logo, menu |
| vanilla, logos skipped | the bar starts over 4 times in 0.3 s |
| Fullrest Repack, logos skipped | the bar starts over 14 times, before the renderer's steps and the navigator's add theirs |
| New Game | two loading screens, the intro video, **a third loading screen**, the world |

**The bar starts over because every step owns all of it.** Upstream's `Loading::Listener` has weighted stages
(`setStages`, `startStage`), and nobody calls them. A step that sets its range therefore empties the bar: each content
file, the record check, the shaders, the content, the store's tail, the navigation mesh.

**A nested load can't have stages, and overwrites its parent's place.** `LoadingScreen::setStages` returns at once
inside another load, so a step can't divide its own share. The range, the progress and the items are one set of fields
for every load open, so a parent that reports after its child counts against the child's range.

**The screen after New Game's video is the navigator's.** A cell change only sets a flag (`Scene::mCellLoaded`).
`World::update` waits for the tiles on the next frame, which comes after the video. Every teleport and every loaded save
can show the same extra screen, often too short to see.

**The start's order is spread over `prepareEngine` and `go`**, with one logo in each. The world and the windows are made
after the screen is gone, over a picture that stands still.

## The design

### A load owns a span of the bar, and a load inside it owns a part of that span

```
start      |------ content ------|--------- renderer ---------|-- navigation --|- world -|
             files | grass | rec   shaders | content | store
```

Each step divides its own share and knows nothing of the others. This is how Unreal's
[`FScopedSlowTask`](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FScopedSlowTask)
and Eclipse's [`SubMonitor`](https://eclipse.org/articles/Article-Progress-Monitors/article.html) nest. One combined
bar is also what [Microsoft](https://fluent2.microsoft.design/components/web/react/core/progressbar/usage) and
[GNOME](https://developer.gnome.org/hig/patterns/feedback/progress-bars.html) ask for.

The interface stays upstream's: `ScopedLoad` opens a load, `setStages` divides it, `startStage` moves on. What stands
behind it moves out of `LoadingScreen` into a class with no GUI in it, where each open load keeps its own place:

```cpp
namespace Loading {
/// How many of the items of a load were begun, of how many.
struct ItemCount {
    std::size_t mStarted = 0;
    std::size_t mCount = 0;
};

/// The loads open now, outermost first, and where the one bar stands.
class SequenceStack {
public:
    /// The outermost load takes the whole bar from its start, a nested one what is left of its parent's stage.
    void open();

    /// Ends the innermost load, the bar at the end of its span and its parent's place as it was. True for the
    /// outermost.
    [[nodiscard]] bool close();

    /// Divides what is left of the innermost load's span by the stages' weights. One that weighs nothing takes none.
    void setStages(std::vector<Stage> stages);
    void startStage();

    void setItems(std::size_t count, ItemBar bar);
    void startItem(std::size_t range);
    void setRange(std::size_t range);
    void setProgress(std::size_t value);
    void increaseProgress(std::size_t increase);

    /// Where the bar stands, 0 to 1: never less than it was since the outermost load opened.
    float getPlace() const;

    /// What the text shows of the innermost load.
    const Stage* getStage() const;
    ItemCount getItems() const;

private:
    struct Sequence {
        float mBegin = 0.f;
        float mEnd = 1.f;
        std::vector<Stage> mStages;
        std::size_t mStartedStages = 0;
        std::size_t mItemCount = 0;
        std::size_t mStartedItems = 0;
        ItemBar mItemBar = ItemBar::PerItem;
        std::size_t mRange = 0;
        std::size_t mProgress = 0;
    };

    /// Never empty: the first is no load's, and takes what is reported while none is open.
    std::vector<Sequence> mSequences{ Sequence{} };
    float mPlace = 0.f;
};
} // namespace Loading
```

`LoadingScreen` keeps the label, the note, the pictures and the pace of its draws. It places the bar when it draws, so
`setProgress` no longer has to skip small steps.

### The start is one table

```cpp
// In `Engine`, private.
struct StartJob {
    /// The job's share of the bar.
    float mWeight;
    void (Engine::*mRun)(Loading::Listener& screen);
};

void Engine::load() {
    constexpr std::array always{
        StartJob{ 4.f, &Engine::loadContent },        // files | groundcover | records, on a thread beside the screen
        StartJob{ 5.f, &Engine::prepareRenderer },    // Renderer::prepareContent: shaders | content | store
        StartJob{ 3.f, &Engine::prepareNavigation },  // World::prepareNavigation
        StartJob{ 1.f, &Engine::startWorld },         // sounds, gates, World::init, player, windows, Lua, scripts
    };
    std::vector<StartJob> jobs(always.begin(), always.end());
    if (!mSaveGameFile.empty()) {
        jobs.push_back({ 4.f, &Engine::openSave });   // StateManager::loadGame, where no quit was asked
    }

    Loading::Listener& screen = *mWindowManager->getLoadingScreen();
    const Loading::ScopedLoad load(&screen);
    screen.setStages(stagesOf(jobs));
    for (const StartJob& job : jobs) {
        screen.startStage();
        const Loading::ScopedLoad own(&screen);
        (this->*job.mRun)(screen);
    }
}
```

```
Engine::go
  createRenderer
  prepareEngine        what the screen itself needs: archives, resources, l10n, Lua, sound, GUI, input
  load                 the table
  one of
    nothing            a save was opened
    company logo, main menu and its music, Morrowind logo
    newGame            --skip-menu
  the loop
```

Each job runs in a load of its own that the runner opens, so a job only calls `setStages` and can't leave one open. A
new job is a line in the table. The order is today's.

### A cell change is one load

`Scene::changeToInteriorCell`, `changeToExteriorCell` and the walked crossing (`Scene::update`) each open one load:

```
outdoors   terrain | cells | the world stands whole (Renderer::standWhole) | the navigator's tiles
a room               cells | the world stands whole                       | the navigator's tiles
```

`changeCellGrid` makes the first two outdoors in a load of its own. The terrain has a stage because it is waited for in
a nested load (`preloadTerrain`), which would else take the cells' share.

The wait for the tiles moves from `World::update` into the change, so it is over before New Game's video. `mCellLoaded`,
`hasCellLoaded`, `resetCellLoaded` and `World::awaitNavigator` go. `StateManager::loadGame` divides its load in two, the
save and the cell change.

## Decisions

- **The start, every cell change and every loaded save go by one rule** *(user)*. Refused: the start alone, which leaves
  New Game its screen after the video, and needs the restarting bar kept beside the new one for play.
- **The archives are opened before the screen, not under it.** The screen's own pictures and fonts are in them. The gap
  was 0.04 s on vanilla and 0.27 s on the Repack.
- **Both logos play after the loading.** A logo first would put a loading screen after it again. It costs the overlap
  with the content's reading, which the company logo hides today: 0.25 s on vanilla, 2.6 s on the Repack.
- **A weight is a share of the bar, not a forecast.** A first start spends minutes in the renderer's and the navigator's
  jobs and a warm one almost nothing, and which it will be is not known when the bar starts. Refused: weights learned
  from the last start, wrong exactly when it matters, after a mod is added.
- **The bar is held from going back by the class, not by each caller.** Upstream's steps set a new range where they
  like.
- **The thread that reads the content opens no load.** What it reports is queued, and what is still queued when it ends
  is dropped. A dropped label costs nothing; a dropped end would leave a load open for good.
- **A table of member functions, not closures.** It reads as the list the user asked for, and a job is found by name.
- **A quit asked under the screen still runs `startWorld`**, as today: the engine's end counts on the world, the
  windows and the Lua worker. The long waits return at once, and the save is not opened.
- **A start into a save plays no logo**, as it opens no menu. Today it plays the company's, and then loads again.

## What must keep holding

- `buildVisibilityGates` runs before `World::init`, whose renderer reads the gates from its own threads.
- **The navigator is told of the scene once a frame** (upstream's `e1bed86d7e`, as each `Navigator::update` costs a
  crossing time). An exterior's change already tells it, so only an interior's gains a call, under its loading screen.
- The wait needs its scene edit closed first, which `awaitRequired` asserts.
- `startStage` clears the label, and opening a load starts its range afresh. So a label or a range is set after them:
  `changeToInteriorCell`, `loadGame` and `saveGame` set theirs before the load opens, and turn round.
- A crossing whose surroundings stand still draws no screen: `LoadingScreen::draw` runs only when a step reports.

## Plan

1. **The spans.** `SequenceStack` in `components/loadinglistener`, with tests of exact places: a load inside a stage,
   one inside a load with no stages, uneven and zero weights, shared items, a range set again, a parent that reports
   after its child closed, more `startStage` calls than stages, a report with no load open, a second outermost load
   from zero. `LoadingScreen` over it, with `saveGame` and `loadGame` turned round.
2. **The start.** `load` and its jobs, the logos in `go`, the stages in `World::loadData` and
   `RtxRenderer::prepareContent`. Content files share their stage (`ItemBar::Shared`) in place of a bar each, in
   `World::loadContentFiles` and in `EsmLoader`'s `shallowLoad`, which reads the groundcover.
3. **The cell change.** One load a change, the navigator's wait inside it, `loadGame`'s two stages.
4. **The documents.** The decisions go to `docs/architecture.md`, upstream's changes to `.notes/UPSTREAM.md`, and this
   file is deleted.

Batches 1 to 3 reach `master` together: until a load's steps are staged, its first one fills the bar, which then stands
full. Batches 2 and 3 are each checked by the same trace on a hidden display: one screen on a start, none after a
video, and the bar's place never falling. Batch 3 moves a wait the harness's stops go through, so it also owes
`./omw repeat --pairs=10`.

## What it changes of upstream's

The user said yes on 2026-12-31 to `engine.cpp`, `loadingscreen.cpp`, `worldimp.cpp`, `scene.cpp` and
`statemanagerimp.cpp` with their headers, which the fork has changed already, and to one word of
`components/esmloader/load.cpp`. The start's part of `engine.cpp` is the likeliest to conflict.
