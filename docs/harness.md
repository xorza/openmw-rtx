# The harness and the tests

*(user)* marks a decision the user made.

`openmw-rtxtool` drives a real game headless. `RtxTool::Session` is both the engine's host and the renderer's run: it
places the world at a stop, moves the camera a frame at a time, holds the clock and the weather, and measures each
frame. The instruments (`instruments/`) know nothing of a world; the model (`model/`) is what a run visits and records;
over it stand what a picture is held against (`pictures/`), what the command line says (`line/`) and a watched run's
keys (`window/`), each a library that knows no engine. What drives the game (`hosted/`) is the program's alone.
`AGENTS.md` lists the commands.

| binary             | holds                                                    |
|--------------------|----------------------------------------------------------|
| `components-tests` | the core, the harness's parsing, the crash notes; any machine |
| `openmw-tests`     | the game side: the renderer, the mirror, the terrain     |
| `rtx-gpu-tests`    | what opens a device; fails without one                   |
| `crash-tests`      | every way a game ends, and the report the catcher left   |
| `disk-tests`       | what the game keeps, on a disk that fails; Linux alone   |

- **The disk fails below the code, not in it** (`failingdisk.hpp`): `disk-tests` puts its own calls before the C
  library's and fails the first, then the second, until a run ends with no fault. What matters is a write that fails half
  way, and that is inside `Platform`. Refused: a fault handed to `FileSystem`, which can only fail a write as a whole.
  The cost: Windows' half of a whole write stays untested.
- **A stop's own time begins on the frame after its world stands whole**, its clock held from the move.
- **The harness's clock has one writer** (`RtxTool::GameClock`), which the stops, a film's track and the keys go through:
  a game's hour, day and timescale written apart let the date and the moons part from the time.
- **What a run records of the game is read before the scripts start** (`RtxTool::GameReading`). They run on a thread of
  their own while the frame is drawn, and may move the camera, turn the hour or pause the world at once: a read during
  the draw would record what was not drawn.
- **A stop ends after its last frame, once the scripts are done** *(user)* (`EngineHost::afterFrame`). It counts the
  game's cells, asks for references and places a figure for a picture, in tables a script may add to. Refused: ending it
  ahead of the next frame, which a run that quits never draws.
- **A clock key is read off SDL, as the weather's are**, so a watched window loads the content a measured run does.
  Refused: scripts in a data folder of the harness's own.
- **The date follows the time, both ways** *(user)*, where the game's own moves on alone: a stop that ran past midnight
  is followed by one placed a day back.
- **A held key runs the time and does not step it** *(user)*: each frame moves the clock by less than a jump, so the
  picture follows it as it does a fast clock. A whole day's move is a cut, as the moons' light goes with it.
- **A verb's plan is a function of its line, and the run's host makes its folders, writes the settings and asks the
  process** (`HostedRun`, `runHosted`), so every plan is made under test, with no engine, and leaves nothing behind.
- **The harness runs without a card where the environment says so** (`OPENMW_RTX_BACKEND=null`), as the game does: one
  spelling, and no option beside it. `bench`, `scene` and `tour` then answer of the host's work alone, and the report
  says so. A command whose answer is the picture refuses, as does a hash, and a tour leaves out the claims about what
  the device did: an empty picture would pass each of them.
- **An A/B ends at the first leg that ran under another premise than its side's first**, and takes the lower median of
  its legs, a figure some leg measured
  ([`statistics.median_low`](https://docs.python.org/3/library/statistics.html#statistics.median_low)). Refused: every
  leg tabled as one switch's difference.
- **A run's record carries its premises, and `benchab.py` refuses two sides that differ in one**, as Google Benchmark
  writes a run's [context](https://github.com/google/benchmark/blob/main/docs/user_guide.md) beside its results.
- **A tour's column is covered by a frame that lacks nothing, whether or not content arrived on it** *(user)*
  (`Rtx::WorldLack`). Refused: the frame a stop measures after, which a column whose stream never idled never showed.
- **A tour flies as the game streams, not settled**: settled, a hand-over stood far longer on the handheld's dense legs
  (`.notes/research/2026-12-02-a-tour-flown-settled.md`).
- **A tour asks the game a place to stand in the rooms it visits and in no other** *(user)* (`WorldMap::mEyeIn`): the
  game answers by loading the room. Refused: the place read off the doors, a second copy of the game's rule.
- **A place's figures are what stood, the most and what was spent** (`RtxTool::BenchPlace`, `RtxTool::Counters`), the
  last differenced between two places, so the loading between them is counted. Refused: sums over the frames a stop
  measures, which left out every covered frame.
- **A run's record names the session that carried its picture** *(user)* (`BenchHeader::mSession`), and its report says
  a remote session's figures are not ones to quote (`.notes/research/2026-12-05-tours-of-the-desk-and-the-handheld.md`).
  Refused: a measured run that fails in a remote session, on a cause not proven.
- **A tour's findings are the board's flags** (`docs/vitals.md`), with the leg and the place each was met at. What a
  player's log would say of a cell, its tour says too, and what only a flight has, a cell outrun or a claim failed, is a
  flag the harness declares. In place of the log a tour takes what was raised itself (`Vitals::Speaks`), as the board has
  one reader.
- **The program lists the flags its line may name** (`RtxTool::gameFlags`), and no library does: each knows its own, and
  a flag left off the list is still found, only not named by `--fail-on` or a file of expected findings.
- **A content's known findings fail no tour** *(user)* (`files/rtx/expected/`), as web-platform-tests' expectation
  files. Refused: every refusal a fault, under which no mod list's tour could pass.
- **The harness digests a mesh only where the host asks for digests** (`MeshTable::keepDigests`). Refused: a digest of
  every mesh the game adds; the device's buffers read back.
- **The hold is held to its own clock, and the zone around it is read and not asserted** (`queue-held`), as Vulkan lets
  a timestamp be written ["at any stage that is logically
  later"](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps). Refused *(user)*: the zone held
  to the time asked; a fixed allowance (`.notes/research/2026-12-01-hold-zone-clocks.md`).
- **The navigator is measured at three levels, each for one question**: `micro nav`, whether a stage is faster and its
  output the same; `nav --build`, how long a player waits; `nav`, how long a question takes in play.
- **`nav` draws nothing and asks its places in several processes** *(user)* (`driver/nav.py`). Its questions are under a
  second of a run, and the rest loads places one after another on one thread. The parts' records are joined into the
  bytes one process writes, so the count changes no verdict. Parts take the CPU from each other, so a question is
  timed by `--parts=1` alone. Refused: several cells loaded at once in one process, which the game's world has no room
  for.
- **The first part prepares the tiles before the others start.** Four that prepared the same empty store together took
  56 s where one took 13.
- **One command holds a navigator change against the code before it** *(user)* (`nav --ab`, `driver/navab.py`). The
  older revision stands in a worktree and runs through its own `omw`, so it needs no switch of today's harness. Refused:
  a revision that needs another set of libraries, since both trees read one and would build whole at every switch.
- **The changed code builds its tiles into an empty store at each comparison.** A tile's key tells two builds apart only
  by the version in it, so code that forgot to raise it would read the old tiles and differ in nothing.
- **Moved meshes are found by their bytes, place by place** (`nav --build --against`). Their keys hold the version and
  change with it, and a digest of the world says that something moved and never where.
- **A bench that judges a change to a tile's build runs on the content's own tiles** (`nav --tiles`), one in N by its
  key, so each kind has the weight it has in the world. They are the player's files and never committed; without them
  the bench builds a made scene of each kind that holds the time. Refused: tiles picked by hand, which is how the bench
  came to build one nearly twice as large as any of the game's.
- **A build bench says a digest of what it was given and one of what it made**, so a change that moves a tile shows in
  the line that shows its time. It runs on one thread and on all, as a gain can shrink where both threads of a core are
  busy (`.notes/research/2026-11-13-preparation-cpu-by-codec.md`).
- **A bench is declared by one CMake call, which registers its smoke run too** (`openmw_add_benchmark`), and `micro`
  builds what it runs, so none is forgotten and none is stale. Refused: Google Benchmark's `compare.py`, which needs
  numpy and scipy.
- **A table is tested through the contract of what owns it**, and a wait is told from none by a delay
  (`Testing::HeldSubmit`).
- **Every waiting loop of a test has a bound** (`TestingOpenMW::WaitBound`), past which it fails naming what it waited for.
- **Qt's painting pool and SDL's libusb thread are off under ThreadSanitizer**: Qt is built without the sanitizer, and
  SDL stops that thread by a plain flag. Refused: a suppressions file, which hides a race rather than the thread.
