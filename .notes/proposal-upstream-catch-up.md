# Proposal: upstream merged with MyGUI 3.5, one owner for the clock, no editor or tools, one symbols file

Upstream moved to MyGUI 3.5.4 on 2026-12-30 (!5394). Our dependency set holds 3.4.3, so the daily merge of it, #134,
could not compile. This makes that merge by hand, with what it needs, and takes out what costs merges and ships nothing.

*(user)* marks a decision the user made. None is open.

## The merge

**Upstream is merged here, by hand, and #134 is closed** *(user)*. The merge needs MyGUI and the clock changed with it,
which is more than the daily workflow's agents can do.

- **It starts from #134's own commits**, whose conflicts are resolved and which still apply cleanly to `master` and to
  `navmesh-preparation`. GitHub keeps them as `refs/pull/134/head` once the branch is gone. What upstream has added
  since is merged on top.
- **It is made on a tree that holds `navmesh-preparation`**, which changes the same harness files as the clock does.
- **It reaches `master` as a merge commit, never squashed**, or the next merge would meet every conflict again.
- **The daily merge has to be off meanwhile.** With #134 closed, its next run would open the same merge again.

## MyGUI

**#134 calls two versions of MyGUI.** Its merge took upstream's 3.5 calls, and its review step then put 3.4's back into
four files. Neither version compiles it, and our code still carries workarounds for 3.4.3.

- **MyGUI is compiled from its source, fetched by a pinned hash** *(user)*, in `cmake/Dependencies.cmake`, as upstream
  does. A new version is then a URL and a hash, with no dependency set to rebuild, and the sanitizers see inside it.
  Refused: its 46,000 lines copied into `extern/`, which pays only if we patch it; the vcpkg port.
- **The version is upstream's, 3.5.4**, so its code and ours are tested against one MyGUI. 3.5.5 is out and passes the
  same type check; it comes when upstream takes it.
- **The target is ours, over MyGUI's own list of sources**, in a folder of its own, `extern/mygui/`. MyGUI's CMake
  project sets options for whole directories, which our presets refuse as an error. A folder, because the flags
  `Dependencies.cmake` gives fetched code, no warnings and no check for undefined behaviour, reach a subfolder's targets
  and not one made in that file itself.
- **No MSDF fonts.** Upstream turns them on, but nothing in its tree uses them, and they bring in msdfgen.
- **None of the vcpkg port's patches is needed.** Six touch MyGUI's tools, demos, platforms and install rules, none of
  which we compile. The seventh, upstream's string fix, is in 3.5.4 already.

The workarounds that go:

- **`Gui::ListBox`** reaches into MyGUI's private members to port `setItemHeight`. 3.5.4's is the same function.
- **`FontLoader` builds every TrueType font twice at a load**, because 3.4.3's first build differed from later ones. In
  3.5.4 a build drops what the face lacks before it makes a glyph, so the second goes. One difference is left: a file
  whose ranges take in the tab gets the face's own at the first build and MyGUI's at the next, so the loader hides the
  tab in the file's ranges. `fontfit.cpp` decides, once it compares every glyph: today it reads the letter A alone.

**Kerning is new, and we turn it off for every font.** 3.5 kerns by default, but book pages are set by our own code,
which does not, so a book and a widget would set one font two ways. It also asks FreeType about every pair of a font's
characters at each build, which is millions of calls for a mod's font that states no range. None of the three shipped
fonts has a kerning table, so nothing we ship changes; the test makes a face that has one.

**What is known:** the 105 sources compile as one target, on Linux. Of the 190 files that use
MyGUI, 181 passed a type check with the changes below. One test failed it, `trackedtext.cpp`, and eight files that need
Recast's headers were not checked.

**What is not:** nothing has been linked or run, and Windows has compiled none of it; the branch's CI is the first to
try. Text is the thing to look at. 3.4.3 added a glyph's left bearing when it drew, and 3.5 wants it in the advance. The
merge moved it there for Morrowind's own fonts, so their widths should stay.

## The clock

**The harness writes the clock in four files, and none can place it.** The stager writes the hour and the day as script
globals. The session and the camera write the timescale as another. The keys go through three Lua scripts, which write
globals again. Since upstream's new clock (#134), a write to `DaysPassed` moves a counter and not the time, so:

- **`--day` and the day keys no longer move the moons**, though the note and the title still count days.
- **An hour back over midnight goes a day wrong.** `sky.lua` takes one off the calendar's day and writes hour 23, which
  the clock reads as 23:00 of the *same* day: 23 hours on, not one back.
- **A move of whole days would be no cut.** `HourWatch` compares hours of the day, so the same hour a day later looks
  like no change, and the denoiser would keep the old moons' light.

```
before                                             after
Staging      ── writes GameHour, DaysPassed        Session ── owns GameClock
Session      ── writes TimeScale                              ├─ the one writer of the clock
CameraDriver ── writes TimeScale, adds up          Staging, CameraDriver, StandingNote ── borrow it
                day * 24 + hour, twice             ClockKeys ── says what was pressed
keys.lua ── event ── sky.lua ── writes globals     keys.lua, sky.lua, hour.lua ── gone
```

- **The game's clock gets a call that places it** *(user)*, forward or back: `DateTimeManager::setGameTime`. `World`
  needs none of its own, as `getTimeManager` hands the clock out.
- **The clock keys move into the harness.** `SkyKeys` already reads the weather's keys from SDL, because what they turn
  is out of a script's reach, and the clock is now such a thing too. Upstream's Lua API gains nothing, and a watched
  window loads the same content list as a measured run. Refused: a Lua call for `sky.lua`, which only we would have.
- **The date follows the time, both ways** *(user)*. Upstream's moves forward alone. Every stop is put on a day, the
  first unless `--day` or a tour says otherwise. So a stop that runs past midnight is followed by one that goes back a
  day, and a date that stayed behind would grow by one each time.
- **Page Up and Page Down run the time on and back while held** *(user)*, two hours of it a second, and the day, the
  date and the moons go with it. They stepped by an hour. A held key moves the clock by less than a jump each frame, so
  the picture follows it as it follows a fast clock. Let go, it says the date and the hour. Insert and Delete still move
  a whole day, which keeps the hour: the way to see one night's moons through all their phases, a new one every three
  days.
- **`HourWatch` watches the game time**, which only grows by the frame's step, so a move of a day is a cut like any
  other. Its arithmetic round the day goes, and so does its allowance for a float's rounding, a hundred thousandth of
  the quarter of an hour it lets pass anyway.
- **Whether the clock is paused is read off the world's timescale**, never kept beside it. `sky.lua` kept its own, which
  a timescale typed in the console or loaded with a save left wrong.

## The editor and the tools

**The editor is our largest source of conflicts, and we do not ship it.** Of the 45 merges whose conflicts could be read
from their pull requests, 16 conflicted in `apps/opencs`, over 44 files. The tools are built, linked and published at
every release, five programs in an archive for each system.

- **OpenMW-CS leaves the tree** *(user)*. Upstream's own edits the same content.
- **The tools are neither built nor shipped** *(user)*: `bsatool`, `esmtool`, `niftest`, `openmw-bulletobjecttool` and
  `openmw-essimporter`. `openmw-iniimporter` stays, as the launcher and the wizard run it.
- **Their sources go too** *(user)*. Code nobody compiles stops compiling, and each merge would still have to resolve
  it. A wanted tool is taken from an upstream build, or its folder brought back.
- **Every path that goes is listed in `.github/kept-deleted.txt`**, so an upstream edit to one holds no merge.

**What a player loses:** importing a save of the original game, which `openmw-essimporter` does. Upstream's !5421, still
open, moves the importer into the game and the launcher, and would bring it back in a merge.

**Their switches go with them** *(user)*, or each reader still has to ask which value is live:

| left behind | becomes |
|---|---|
| `Settings::Manager::load(config, bool loadEditorSettings)`, five branches | `load(config)` |
| `openmw-cs.cfg` in `settings/parser.cpp`, `defaults-cs.bin`, the launcher's `openmw-cs.log` | gone |
| `foreach(component game tools)`, in `Install.cmake` twice and in `crashcatcher/CMakeLists.txt` | the one component |
| `component` in `install`, `archive_stem`, `installed_programs`, `_archive_windows` | gone |

`--component game` itself stays: it keeps a dependency's own install rules out of the package.

## The symbols

**A release has one symbols file for both systems** *(user)*, `OpenMW-RTX-<version>-symbols.zip`, so whoever reads a
crash need not know the player's system. Linux files a program under `openmw/<id>/` and Windows under
`openmw.pdb/<id>/`; in release 26.12.6 the two stores share no path.

`omw archive` leaves a folder. The release job already lays both systems' files into one place and zips each folder
there, but *under its own name*, and `omw crash` looks at the zip's root alone. A zip made that way was tried on today's
lookup, which found nothing.

```
OpenMW-RTX-<v>-symbols.zip          before: looked up at the root alone
└─ OpenMW-RTX-<v>-symbols/          after:  at the root, or in the one folder that wraps it
   ├─ openmw/<id>/openmw.sym
   └─ openmw.pdb/<id>/openmw.sym
```

- **The reader finds the store, whether wrapped or not**, in a zip and in a folder alike. Released zips have no wrapper
  and must stay readable, and an unpacker may add one. Refused: zipping the symbols another way than the other folders,
  which leaves the rule in the workflow, where no test reaches it.
- **It takes out only the program the dump names**, for each dump of a package anew. It unpacks the whole zip once
  today, which would now be both systems'.
- **Both legs compress their artifact.** Linux's sets no compression today, and would now upload 271 MB of text.
- **The size** is near 55 MiB, from 81 in two files: about a third of that is programs that are gone by then. The cost
  is that a reader fetches both systems' symbols to use one.

## Vectors

**Our own code moves from OSG's vectors to glm where upstream's beside it has moved, and no earlier.** Upstream's Lua,
sound and settings are glm already, and !5939, still open, does the navigator. `components/nav` follows once that lands,
as its callers will then speak glm. The ray tracer's core waits until the game hands it glm: moving first would only add
conversions. This is a suggestion, and no batch below depends on it.

## Decisions

- **Two edits to upstream's shared code** *(user)*, each recorded in `UPSTREAM.md`:
  - `datetimemanager`: `setGameTime`, and `setDay` going back, about 15 lines;
  - `settings.{hpp,cpp}`, `parser.cpp`, `settingspage.cpp`: the editor's branches out, about 25 lines. The cost is a
    conflict where upstream edits beside them.

## Target

### Types

```cpp
// apps/openmw/mwworld/datetimemanager.hpp — upstream's class
class DateTimeManager {
public:
    /// Places the game time, either way, in seconds as `getGameTime` gives it. The date moves by the same days, and
    /// the day counter keeps its shift.
    void setGameTime(double seconds);          // asserts seconds >= 0: only the harness calls it
    // `jumps` goes: HourWatch was its one user
};
// setDay(day) takes a day below 1 as one of the months before. A script's write is clamped to 1 where it comes in
// (`variableWritten`), as it was.

class HourWatch {                              // the fork's own
public:
    /// Whether the game time, in hours, moved from the last call's by more than `step` and `sStepPastHours`, together.
    bool jumped(double gameHours, double step);
    void reset();
private:
    std::optional<double> mSeen;
};
```

```cpp
// apps/rtxtool/window/clockkeys.hpp
struct ClockPress {                            // what the keys ask of this frame
    bool mPause = false;                       // /
    std::int32_t mSpeedSteps = 0;              // , and .
    std::int32_t mDays = 0;                    // Insert and Delete
    std::int32_t mRuns = 0;                    // Page Up and Page Down, while held: 1 on, -1 back, 0 neither or both
    bool mLetGo = false;                       // the frame they stopped
};
class ClockKeys {
public:
    ClockPress listen();
private:
    KeyEdge mPause, mSlower, mFaster, mDayOn, mDayBack;
    std::int32_t mRan = 0;                     // the last frame's mRuns
};

// apps/rtxtool/model/clockturn.hpp — what the keys come to, with no world, so it is tested alone
/// The scale `steps` powers of two from `scale`, counted from `own` and held between ×1/8 and ×1024. One between two
/// powers steps to the nearer one on the side asked for.
float steppedScale(float own, float scale, std::int32_t steps);
/// How fast a held key runs the time, in hours of it a second.
inline constexpr double sHeldHoursPerSecond = 2.0;
/// `hours` since day 0 began, moved by `hoursOn` and by whole days. Hours back stop at day 0's midnight; days back stop
/// at day 0 and keep the hour.
double turnedHours(double hours, double hoursOn, std::int32_t daysOn);

// apps/rtxtool/hosted/gameclock.hpp
/// The world's clock as a run moves it: the harness's one writer of the time and its pace.
class GameClock {
public:
    /// Or why not: a world whose timescale is not above nought has no speed to cross a sky at.
    static Result<GameClock, std::string> ofTheWorld();

    float getOwnScale() const;                 // the timescale the session began at
    float getScale() const;                    // the world's now, nought while it is paused
    double getHours() const;                   // the game time, in hours
    std::int32_t getDay() const;               // counted from a new game's first day, as `--day` is
    float getHour() const;

    void stand(std::optional<std::int32_t> day, std::optional<float> hour);  // what is not given stays
    void setScale(float scale);
    /// Moves by the keys over a frame of `seconds`, and says what they did, or nothing: a held key speaks once, as it
    /// is let go.
    std::optional<std::string> turn(const ClockPress& press, float seconds);

private:
    float mOwnScale;
    std::int32_t mFirstDay;                    // the content's own `DaysPassed`
    float mResumed;                            // what a pause gives back: the last scale above nought it saw
};
```

`Session::mOwnTimeScale` becomes `std::optional<GameClock> mClock`. `CameraDriver::mOwnTimeScale` and
`Staging::newGameDaysPassed` go.

```python
# driver/crash.py
def store_root(module: Module, source: Tree) -> Tree | None:   # Tree: a Path, or a zipfile.Path
    """Where the store that holds `module`'s symbols begins in `source`: at its root, or in a folder that wraps it."""
# store_of: takes out of a zip only what lies under the module's own folder
# symbols_for: looks for `*-symbols.zip` and `*-symbols/` in out/dist/, the newest first

# driver/package.py
def symbols(folder: Path, name: str) -> None:   # leaves out/dist/OpenMW-RTX-<v>-symbols/, emptied first
```

```cmake
# cmake/Dependencies.cmake, inside the block that holds the fetched projects' flags
FetchContent_Declare(mygui   URL …/MyGUI/mygui/archive/refs/tags/v3.5.4.zip    … SOURCE_SUBDIR not-a-project)
FetchContent_Declare(pugixml URL …/zeux/pugixml/archive/refs/tags/v1.16.tar.gz … SOURCE_SUBDIR not-a-project)
FetchContent_Declare(utfcpp  URL …/nemtrif/utfcpp/archive/refs/tags/v4.1.1.tar.gz … SOURCE_SUBDIR not-a-project)
add_subdirectory(extern/mygui EXCLUDE_FROM_ALL SYSTEM)

# extern/mygui/CMakeLists.txt
find_package(Freetype REQUIRED)                 # here, as a target the parent finds later is not seen from a subfolder
add_library(mygui STATIC …)                     # MyGUIEngine.list's SOURCE_FILES and pugixml.cpp
add_library(MyGUI::MyGUI ALIAS mygui)           # PUBLIC: its headers, MYGUI_STATIC, MYGUI_DONT_USE_OBSOLETE.
                                                # PRIVATE: MYGUI_BUILD, pugixml, utfcpp, FreeType, and /w on MSVC
```

### Calls

```
Session::beginStop()
├─ GameClock::ofTheWorld() -> Result<GameClock, string>                 once; an error abandons the run, as today
├─ SessionRequest::mPlanWhereTheWorldStands(getOwnScale())              a tour's, once
├─ Staging::stage(stop, request, GameClock&) -> Result<Hold, string>
│  ├─ GameClock::stand(day, hour)
│  │  └─ DateTimeManager::setGameTime(seconds)
│  └─ World::advanceTime(0.0, false)                                    stays: it settles the weather
├─ GameClock::setScale(own * mClockTimes)
└─ CameraDriver::begin(stop, const GameClock&)                          a track runs from getHours

Session::beforeFrame()                                                  the keys only where somebody plays the run
├─ ClockKeys::listen() -> ClockPress
├─ GameClock::turn(press, Environment::getFrameDuration()) -> optional<string> ── WindowManager::messageBox
│  └─ steppedScale, turnedHours
└─ CameraDriver::step(stop, measured, seconds, GameClock&)              a track's pace: getHours, setScale

Session::beginStop()
└─ StandingNote::begin(place, GameClock::getFirstDay())                 the day the note's day is counted from

World::updateWeather()
└─ HourWatch::jumped(game hours, step) -> bool ── RenderingManager::notifyCut     every jump, a day's too
```

### Layout

| library | gains | loses |
|---|---|---|
| `openmw-rtxtool-window` | `clockkeys` | |
| `openmw-rtxtool-model` | `clockturn` | |
| `openmw-rtxtool`, `hosted/` | `gameclock` | the scripts' data folder and content file |
| `openmw-rtxtool-line` | | `keysDirectory`, the copying of `files/rtx/vfs` |

No edge is new: `hosted/` already links `window/` and `model/`, which know no engine.

## Plan

Each batch leaves the build and the tests green. The gate runs at the end of each but the fifth, which the driver's own
checks cover.

All of it goes on one branch, and **no release is made before the third batch**: `--day` does not move the moons until
the second, nor a window's day keys until the third.

### 1. The merge and MyGUI 3.5.4

- [x] Disable the `Upstream merge` workflow, until the branch is in `master`.
- [x] Merge `refs/pull/134/head`, then what `upstream/master` has past it. The items below make it compile.
- [x] `Dependencies.cmake`, `extern/mygui/`: fetch MyGUI, pugixml and utfcpp by hash, and build the target; the import
      goes.
- [x] `files/licenses/`, `Install.cmake`: the three licences, which the vcpkg set no longer supplies.
- [x] `bookpage.cpp`, `mapwindow.cpp`, `windowmanagerimp.cpp`, `widgets.cpp`: back to the merge's own version,
      `0b0f405daf`, which has upstream's 3.5 calls.
- [x] `listbox.{hpp,cpp}`: `Reach`, its tags, the version assert, `setItemHeight` and `getItemHeight` go.
- [x] `layout.hpp`, `list.cpp`: include `<cassert>`; `mapwindow.hpp`: `<set>`. MyGUI's headers no longer bring them, and
      upstream's !5962 does the same.
- [x] `trackedtext.cpp`, the test: walk `getResources()`.
- [x] `fontfit.cpp`: `Raster` holds every code point its fonts' files name and MyGUI's own five, not the letter A. One
      case gives a face with a glyph for the tab a range that takes it in; no shipped one has it where FreeType looks,
      so the test makes it of `DemonicLetters.ttf`. First, so that the test is seen to hold with both builds.
- [x] `FontLoader::loadTrueTypeFont`: state `Kerning` as off, hide the tab, and drop the two calls of `rasterize`. In
      `rasterize`, the range from `Selected` to `NotDefined` goes, which 3.5 drops itself. The tab's stays: a rebuild
      finds MyGUI's own among the code points and would give it the face's glyph.
- [x] By eye: a book, the journal, a long list, both maps' arrows, the level-up window, and a change of scale and of
      font size in the game.

### 2. The setter

- [x] `DateTimeManager`: `setGameTime`, and `setDay` going back. Tests: back over a month's and a year's start, there
      and back again to the same date, the day counter's shift kept, a script's day still clamped to 1.
- [x] `HourWatch` on game hours; `jumps` goes. Tests: a midnight passed by a step is no jump, a whole day is one.
      The case of a script that holds 23.99999 over midnight turns into a jump, as the clock does move a day there.
      The comments in `renderer.hpp`, `renderingmanager.hpp` and `worldimp.hpp` that say "the hour" follow.
- [x] `Staging::stage`: one call of `setGameTime` in place of the two globals. The comments that say a day moves the
      moons alone or leaves the month follow: `stager.cpp`, `place.hpp`, `film.cpp`.
- [x] `./omw shot --views=all --upscaler=off` against a baseline of `master`, and once with `--day=1`, whose moons must
      differ from day 0's; `./omw repeat --pairs=10`.

### 3. The harness's clock

- [x] `clockturn`, `clockkeys`, `gameclock`; `Session`, `Staging`, `CameraDriver` and `StandingNote` go through them.
      Test `steppedScale` at both bounds, on a power and between two, and `turnedHours` over a midnight both ways, at
      day 0's midnight, and a day back from day 0.
- [x] `files/rtx/vfs/`, its copying, `keysDirectory`, `hostedgame.cpp`'s use of it, the two tests that read it and the
      two names in `test_package.py` go. The comments in `homekey.cpp`, `skykeys.hpp`, `navigationkeys.hpp` and
      `skycrossing.hpp`, and `--day`'s help, name the new home and what each key now does.
- [x] `./omw repeat --pairs=10`, and a film's take against one made before, as its clock now runs on doubles: 0.003
      of 255 levels a pixel apart at most frames, and the same to the byte under a clock of one pace.

### 4. The editor and the tools

- [x] `apps/opencs`, `apps/opencs_tests`, `extern/osgQt`, `files/opencs`, `files/openmw-cs.cfg`,
      `files/org.openmw.cs.desktop`, `files/windows/opencs.rc`, `files/windows/openmw-cs.ico` and the five tools'
      folders in `apps/` go. With them their lines in `CMakeLists.txt`, `extern/CMakeLists.txt`, `files/CMakeLists.txt`,
      `cmake/Tests.cmake` and `test_listing.py`.
- [x] What only these read in `components/` goes, nine headers with their sources: `compiler/nullerrorhandler`,
      `esm3/debugprofile`, `esm3/filter`, `esm3/mappings`, `esm3/selectiongroup`, `esm4/typetraits`, `fg/tri` with
      `testfgtri.cpp`, `misc/weakcache`, `resource/foreachbulletobject`. A build confirms each.
- [x] `Settings::Manager::load(config)`, the parser's branch, `defaults-cs.bin`, the launcher's log entry.
- [x] `Install.cmake`, `crashcatcher/CMakeLists.txt`: the one component.
- [x] `package.py`: `COMPONENTS`, `LINUX_TOOLS_LIBRARIES`, `_archive_linux_tools`, `pack_tarball` and the `component`
      parameters go, with their tests.
- [x] `kept-deleted.txt`, `UPSTREAM.md`, `README.md`, `docs/build.md`, and the release notes' line on the tools.

### 5. The symbols

- [x] `crash.py`: `store_root`, and only the module's own folder taken out of a zip. Tests: a store at the root, one
      wrapped in a folder, both as a zip and as a folder, another build's in each, and two programs' dumps read one
      after the other out of one zip.
- [x] `package.py`: `symbols` leaves the folder. A second run under one name holds the second build's alone.
- [x] `rtx-release.yml`: `compression-level: 6`, the matrix key gone, and the zip step named for every folder.
- [x] `README.md`, `driver/main.py`'s help, the release notes.
- [x] `omw lint driver`, the driver's tests, and a dump read out of two systems' stores joined and zipped as the
      release job does it.
- [ ] A release run by hand, once this is on `master`, whose two artifacts are joined and read once with `omw crash`. No
      release has to be made to see the join.

### 6. The dependency set

- [ ] `mygui` and its port go, Qt's `opengl` and `egl` features, which only the editor used, and `qtwayland`, the compositor nothing links.
      The set is published once.
- [ ] The branch goes into `master` as a merge commit, and the `Upstream merge` workflow is enabled again.
- [ ] The lasting decisions fold into `docs/build.md`, `docs/harness.md` and `docs/interface.md`; `mygui3.5` leaves
      `todo.md`; this file is deleted.
