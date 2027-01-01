# Proposal: vitals, one place that knows how the game is doing

The game gets one board. Every part writes its headline numbers there and raises a flag where something is wrong. From
the board come the lines in the log, the harness's findings, and what a crash report says of the minutes before it.

It is a flight recorder: always on, bounded, and read after the fact, as
[Java's](https://openjdk.org/jeps/328) is. **Nothing leaves the machine.** It is not called telemetry for that reason.

The threads and files are its largest new source. They and the board build on the owners that
`proposal-threads-and-files.md` brought. Costs are in `docs/research/2027-01-02-what-noting-a-wait-costs.md`.

## What is wrong

- **What the game knows of itself is in many places, and most is read by the harness alone.** Hitches, starved
  textures, stand-ins and repeated log errors are findings of a tour. A game somebody plays has nobody judging it.
- **A crash report says what each thread was doing, and nothing of how the game was.** Not that memory was nearly gone,
  nor that the card had been over its budget for a minute.
- **A game the system killed leaves one line:** "the system or another program ended it". Running out of memory is the
  likely reason, and nothing says whether it was. Nor does such an end make a package.
- **A slow frame does not say why.** A hitch says `update 14.5`. It cannot say that 12 of those were a wait for a lock
  that a loader held while it read a file.
- **The game times its own stages, and nobody looks.** Scripts, mechanics, physics and Lua are each timed every frame,
  for an overlay that only the OpenGL renderer draws. So `update` stays one number.
- **Problems hide while they are small.** A file opened 11,406 times was found by chance, with `strace`.
- **Failures of the disk are untested.**

## The board

```
who knows                     the board                          who reads
─────────                     ─────────                          ─────────
renderer, residency ─┐   figures    256 numbers, as of now    ┌─ the log: what went wrong, and why
caches, navigator    │   history    2 minutes by the second,  ├─ the harness: findings, record, A/B
threads, files       ├─►            2 hours by the minute     └─ the crash monitor: log and dump,
the game's stages    │   incidents  what was flagged, counted      also for a game that was killed
the log, the machine ┘
```

Three kinds of thing stand on it, and a part hands over only these:

- **A figure** is one number: memory held, tiles waiting, the last frame's time. Its owner stores it when it has it,
  which costs 0.2 ns. Nobody is called back for it.
- **An incident** is a flag that was raised: what, about which thing, how often, how bad at worst, when first and last.
- **A limit** is a rule as data: this figure, past this bound, for this long, raises that flag.

What a report always says anyway, as the version and the device, stays with `Crash::annotate`.

```cpp
// components/vitals, a leaf over common, as the crash monitor reads its block
namespace Vitals {
enum class Unit : std::uint8_t { Number, Bytes, Milliseconds, Share };
enum class Kind : std::uint8_t {
    Level,      // as it is now
    Total,      // only grows: kept in the history, and judged, as so much a second
};

/// One number on the board, written by one thread: a relaxed store.
class Figure {
public:
    void set(double value) const;
};

enum class Weight : std::uint8_t {
    Fault,      // something is broken: wrong, failed or lost
    Cost,       // a player feels it
    Sign,       // neither, and it may be the reason for one that follows
};

/// How the log tells of it.
enum class Said : std::uint8_t {
    Once,           // the first time for each subject
    TenSeconds,     // the worst of each ten seconds
    Already,        // whoever raised it has logged it
};

/// Declared by whoever raises it, beside its code. Each library lists its own.
struct Flag {
    Common::Label mName;
    Weight mWeight;
    Said mSaid = Said::Once;
};

/// Raises `mFlag` once `mFigure` was past the bound for `mFor`, and again only after it came back.
struct Limit {
    Figure mFigure;
    enum class Side : std::uint8_t { Over, Under } mSide;
    double mBound;
    std::chrono::seconds mFor;
    const Flag* mFlag;
};

struct Met {
    std::string_view mSubject;      // what it is about: a lock, a file, a script. Counted once each
    std::string_view mNote = {};    // what it came to, kept from the worst
    double mWorst = 0.0;
};

/// One flag about one subject, as the board's reader takes it.
struct Incident {
    const Flag* mFlag;
    std::string mSubject, mNote;
    std::uint64_t mTimes;           // since it was last taken
    double mWorst;
    std::chrono::steady_clock::time_point mFirst, mLast;
};

/// What the room holds, about 500 KiB: names as text and no pointer, as another process reads it. That process is this
/// same executable, so it needs no version. An incident's row carries a sequence, as a crash note does, so one half
/// written is seen to be.
struct Block;

class Board {
public:
    /// In `room`, which another process may map, or in memory of its own where that is empty.
    explicit Board(std::span<std::byte> room);

    /// While the game starts. Past 256 none is kept, and the board says how many.
    Figure addFigure(Common::Label name, Unit unit, Kind kind);
    void addLimit(const Limit& limit);

    /// Any thread. Allocates nothing and logs nothing.
    void raise(const Flag& flag, const Met& met);

    /// Judges the limits and keeps a row of history.
    void sample(std::chrono::steady_clock::time_point now);

    /// What was raised since it was last asked, for the one reader the process has.
    void takeRaised(std::vector<Incident>& into);
};

/// The block's last minutes in words, and its history as a table of text.
void describe(const Block& block, std::vector<std::string>& into);
void describeHistory(const Block& block, std::string& into);
} // namespace Vitals

// components/vitals/watch, a library of its own, over debug, platform and threads
namespace Vitals {
enum class Speaks : std::uint8_t {
    InTheLog,
    Never,          // somebody else takes what was raised
};

/// Once a second: reads the machine, samples the board and writes the log.
class Watch {
public:
    Watch(Threads::ThreadSystem& threads, Board& board, Speaks speaks);
};
} // namespace Vitals

// components/crashcatcher
namespace Crash {
/// The room for a board in the memory shared with the monitor. Empty where no monitor watches.
std::span<std::byte> boardRoom();
} // namespace Crash

// components/startup
namespace Startup {
/// Counts each line logged, and raises `log-error`, `log-warning` and `log-repeats`. Null before the board goes.
void countLogInto(Vitals::Board* board);
} // namespace Startup
```

```
main, the game's and the harness's
  ── Board, in `Crash::boardRoom()`   made first, and gone last
  ── ThreadSystem, FileSystem
  ── Watch ── its thread              the machine, a sample a second, the log
  └─ Engine(…, Board&)                each part below takes the board as it takes the threads and the files
       ── RendererSpec::mBoard ── RtxRenderer           the frame, the picture, video memory, the card
       ── ResourceSystem ── CacheBudget, MemoryArbiter  memory and caches
       ── World ── Navigator, PhysicsSystem             tiles that wait, steps left out
       ── LuaManager, ScriptManager                     scripts that failed, Lua's memory
       ── StateManager                                  saves
       ── StageFigures, a `Debug::FrameStats`           the game's stages
the log → Board                       `Startup::countLogInto`
the run ── FrameJudge → Board         `PlayedRun` or the harness's own, after each traced frame
the crash monitor ── its own map of the same memory → `describe`
```

- **The general part knows none of its users.** It names no renderer, no lock and no script. A new source adds a figure
  and a flag in its own files.
- **The board holds headlines.** Tables with a row for each lock or file stay with their owners, and are read at the
  end of a place or a session.
- **Each part writes its own figures and raises its own flags.** None reports for another.
- **Bounds:** 256 figures, 120 rows by the second and 120 by the minute, 512 incidents with 256 bytes of subject each,
  as an expected finding is known by its whole text. At the bound, the row met longest ago gives way, and its flag keeps
  the count.
- **A second the game did not live is no incident.** Samples a long time apart mean that the machine slept or a
  debugger held the game. What a loading screen or a hidden window took is taken out of a frame before it is judged,
  and a paused game's frames are not judged.

### How a part reaches it

**By its constructor, as it gets the threads and the files.** A part that only has numbers takes the board, makes its
figures and lets go of it. One that raises flags keeps the reference. Nothing is handed along with a call.

```cpp
CacheBudget::CacheBudget(Vitals::Board& board)
    : mHeldFigure(board.addFigure("caches held", Vitals::Unit::Bytes, Vitals::Kind::Level)) {}

mHeldFigure.set(static_cast<double>(held));     // where the number changes, on any path
```

Small parts inside do not take it. They return what happened, and the owner that has the board tells it, as the physics
does for its steps. A script's container finds the board at the `LuaState` it holds already.

Two things have no constructor to take it through:

- **Locks, waits and files** note to the calling thread's own `ThreadVitals`. The `ThreadSystem` made that, and the
  `FrameJudge` and the `Watch` read it. So a lock never knows that there is a board.
- **The log** is the process's own already, and is given the board once, by `main`.

### What goes into the log

**The log speaks when a player would have noticed.** That is the advice of
[Google's SRE book](https://sre.google/sre-book/monitoring-distributed-systems/): report symptoms, and keep causes to
explain them.

- A **fault** or a **cost** is written the first time it is met for its subject, and its count at the session's end.
- A **sign** is never written alone. It is written beside the next fault or cost, and in a crash report.
- A frame of 100 ms or more is a cost: at most one line in ten seconds, for the worst.
- What its owner logs already, as content refused or a validation error, is counted and not said again.

```
[W] A frame took 240 ms: update 228, waited 180 for "object cache", held by "work queue", 176 of it at a file
    Just before: memory available 310 MB (memory-low, 40 s), swapped in 90 MB/s
```

The `Watch` writes the log, not `raise`. So a flag raised about the log cannot call itself, and a thread that raises one
never waits for the log's file.

### What a crash says

The board lies in the memory that the game already shares with its crash monitor, next to the heartbeat. The monitor
maps it, so **it can read the board when the game is gone**, even after a kill that no handler sees.

**One kill takes the monitor too.** Linux's `systemd-oomd`
[kills every process of a group](https://man7.org/linux/man-pages/man8/systemd-oomd.service.8.html), and the monitor is
in the game's. So nearly no memory left is a cost, `memory-out`, which the log gets within seconds of it.

- **A crash or a hang:** the monitor writes the words into the log and the dump's summary, and the history as a table of
  text into a stream of its own, which `omw crash` prints.
- **A kill:** the monitor writes the same words under its last line. No package is made, as today, so a player sends the
  log.
- **The public issue** gets the words too, after the summary, and they are what is cut to fit. Windows refuses a link
  past about two thousand characters, and the issue then opens with its title alone.
- **A subject that is a file is its name in the game's data, or its bare name**, never a path, and the monitor writes
  the player's home as `~` wherever a note still spells it.

```
[E] The game ended without reaching its end and left no report: the system or another program ended it
    In the last minute: memory available 2.1 GB → 90 MB, this game 9.8 → 11.9 GB, machine stalled for memory 64%
    Flagged: memory-low 41 s before the end; cache-thrash, 212 times, worst "models"
```

Only the monitor formats and writes, so a crashed process is asked for nothing. Java's recorder dumps from inside the
crashed process, and
[crashed again doing it](https://bugs.openjdk.org/browse/JDK-8249878).

## What it watches

Threads and files have their own sections below. Most of the rest is known today and never reaches a player's log. A
flag is a cost where nothing else is said.

| of | figures | today | flags, and when raised |
|---|---|---|---|
| the frame | its time, and its stretches | in the harness and the session's last line | `hitch`: slow, and 1.5 times the frame before; else `slow-frames` |
| the game's stages *(new)* | input, scripts, mechanics, physics, world, Lua, windows | timed, for an overlay we do not draw | none: a slow frame names its stage |
| memory | the game's, what the system has left, the heap's free, the caches' and their budget | the harness | `memory-low` *(sign)*: under 1 GB for 5 s; `memory-out`: under 256 MB for 2 s; `cache-thrash` *(sign)*: 50 entries a second loaded again, for 3 s |
| video memory | held, budget, the content's share | the session's end | `video-over-budget` *(sign)*: for 5 s; `starved` |
| the card | time waited for it, its faults, validation errors | crash text, log | `device-lost`, `validation-error` *(faults)* |
| the picture | stand-ins drawn, textures below their want, content refused | tour findings | `stand-in`, `below-want`, `refused` *(fault)* |
| the machine *(new)* | stalls for memory, disk and CPU, swapping, power mode | the harness, Linux | `machine-stalled` *(sign)*: a fifth of the time, for 3 s |
| page faults of the frame's thread *(new)* | those that went to the disk; 93 ns a reading | nobody | none: a name for part of `frame-unnamed` |
| scripts *(new)* | Lua's memory | the overlay of the OpenGL renderer | `script-failed` *(sign)*, by the script's name |
| the physics *(new)* | its steps a second | nobody | `physics-behind` *(sign)*: it had more steps to take than it may, and took fewer and longer ones |
| saves *(new)* | how long the last one took, and its size | a line in the log | `save-slow` *(sign)*: over 1 s |
| the log *(new)* | lines a second, distinct errors | a tour's tally | `log-error` *(fault)*, `log-warning`; `log-repeats`: one line 100 times; `log-flood`: 100 lines a second for 5 s |
| the navigator | tiles waiting near the player | its own statistics | `paths-late`: some, for 5 s |
| growth *(new)* | what each level was ten minutes in, and at the end | the closing leg of a tour | none: a line at the session's end |
| the board itself *(new)* | what found no room, how long a sample took | nobody | `vitals-full` *(sign)* |

Left out, each for its reason:

- **The card's clock and heat in a played game.** The reader is a vendor's library, and a slow card shows as time
  waited for it. The harness keeps reading them.
- **Each shader zone's time in a played game.** Its timestamps are off there by design.
- **Values that were not finite in a played game.** Counting them needs the measured shaders.
- **Anything for each character or object.** That is a profiler's work.

## The frame: every millisecond has a name

A thread is always in one of four states, and together they make the whole frame:

| state | read from |
|---|---|
| it ran | the thread's CPU time |
| it was ready, and no CPU was free | Linux's `schedstat`; Windows does not say, and there it counts as the last row |
| it stood in a wait or a call we named | the notes below, less what it ran or was ready within them |
| it stood still for a reason nobody named *(new)* | what is left over |

**The last row is the detector of hidden issues.** It holds the driver's own locks, the heap's, and pages fetched from
disk. The frame's figures already work this way: a row that does not close is a stretch nobody has named.

**Only what stood still counts as named.** A thread that was woken still waits for a CPU, and a read from memory runs
on one. Counted whole, such a stretch would be in two rows, and the rest would come out too small. So the frame's
thread, and no other, reads its clocks at both ends of a named stretch. That is about 1 µs each, and a frame has few.

**A frame is judged by one rule in both, the game and the harness.** Hitches, slow frames, stand-ins and textures below
their want move from the tour's watch into a `FrameJudge`. Each run holds one and is told what is slow: over the budget
for a tour, 100 ms for a played game. The tour judges only the frames it measures, as now, and its watch keeps what only
a flight has: its legs, its places, what the content is known to do.

```cpp
// apps/openmw/mwrender/rtx/frame
namespace MWRender {
class FrameJudge {
public:
    FrameJudge(Vitals::Board& board, std::chrono::nanoseconds slow);
    void judge(const FrameReport& report);
};
// `FrameReport` gains
//     std::optional<Rtx::FrameSpend> mClosed;  the frame behind, closed by this one's arrival: what a hitch is read in
//     Common::FrameShare mShare;               with the notes (step 9)
} // namespace MWRender
```

## Threads and files: one kind of note

Whatever a thread does that may take time, it notes, in one shape.

```cpp
// components/common/vitals
namespace Common {
/// What a report calls a thing: a literal, equal to another of the same text. `LockName`, renamed: locks, threads,
/// batches and the disk's calls are named by one type.
class Label;

enum class Doing : std::uint8_t {
    Lock,           // waited for a lock another thread held
    Wait,           // waited to be told something
    Call,           // stood in a call to the system that may block: an open, a read
    Turn,           // did one piece of work
    Batch,          // ran a batch, from its first piece to its last
    Queued,         // what a piece of work lay waiting in a queue
    Full,           // found a queue or a pool at its bound
    BehindIdle,     // of `Lock`, the waits for a thread at idle priority
    BehindCall,     // of `Lock`, the time its holder stood in a `Call`
};

struct Deed {
    Doing mDoing;
    Label mLabel;
    std::chrono::steady_clock::time_point mBegan;
    std::chrono::nanoseconds mTook;
    std::uint64_t mBytes = 0;
    std::optional<Label> mBy;       // the thread that held the lock or gave the word, where known
    std::uint64_t mSubject = 0;     // whoever notes it says what it means: the disk, which file
    std::uint64_t mAt = 0;          // and where in it
};

/// How many times fell into each of 16 steps to a doubling: a percentile is at most 6.25% high.
class TimeSpread;

/// How often, how long in all, how many bytes, and how the times spread. Only grows, so two readings' difference is
/// what a place spent.
struct Tally {
    std::uint64_t mCount, mBytes;
    std::chrono::nanoseconds mSum;
    TimeSpread mSpread;
};

/// What one kind of thread did, by `Doing` and `Label`. Its threads add to it, any thread reads it.
class RoleTallies;

/// What a thread is at now, in a table of the process's own that outlives every thread: who it is, whether it is idle,
/// what it waits for and since when, and how long it has stood in calls.
class ThreadSlot;

/// The orders locks were taken in, by name (see "Checks").
class LockOrder;

/// The last deeds of every thread, where a run asked for a trace. The oldest are written over.
class DeedLog;

/// What a frame is measured by.
struct FrameShare {
    std::chrono::nanoseconds mRan, mNamed;
    std::optional<std::chrono::nanoseconds> mReady;
    std::chrono::nanoseconds mInCalls;      // whole, run or not: a share of the frame, not a state
    std::optional<Deed> mLongestWait, mLongestCall;
};

/// Where the calling thread notes: made by the `ThreadSystem` on the thread's own stack, and found through a
/// `thread_local`. A thread a library started has none, and notes nothing.
class ThreadVitals {
public:
    static ThreadVitals* ofThisThread();
    void note(const Deed& deed);
    /// Since it was last asked. The frame's thread alone keeps one.
    FrameShare takeFrameShare();
};

/// A wait that is no `Mutex`'s and no `Condition`'s: the card, a future, a sleep. `on` is the thread waited for.
class WaitScope {
public:
    explicit WaitScope(Label what, std::optional<Label> on = std::nullopt);
};
} // namespace Common

// components/threads
struct RoleFigures {
    Label mRole;
    std::uint32_t mAlive, mStarted;
    /// By the ones that ended; `threadsOfThisProcess` says it of those alive.
    std::chrono::nanoseconds mRan;
    std::optional<std::chrono::nanoseconds> mReady;
    const Common::RoleTallies* mTallies;
};
class ThreadSystem {
public:
    /// The thread that makes it is the frame's. `log` is where a traced run keeps its deeds.
    ThreadSystem(std::size_t cpus, Common::DeedLog* log);
    void read(std::vector<RoleFigures>& into) const;
};

// components/disk
struct FileFigures {
    std::uint64_t mSize, mOpens, mReads, mReadBytes, mDriveBytes, mWrittenBytes, mFailures;
};
struct DiskFigures {
    std::uint64_t mNotThere, mFailures, mOpenNow, mOpenMost;
};
class FileSystem {
public:
    /// Asserts that every file it opened is closed.
    ~FileSystem();
    /// A file's row is its index, which never changes.
    DiskFigures read(std::vector<FileFigures>& into) const;
    const std::filesystem::path& pathOf(std::size_t row) const;
};

// components/platform
struct ThreadUse {
    std::uint64_t mId;
    std::string mName;
    std::chrono::nanoseconds mRan;
    std::optional<std::chrono::nanoseconds> mReady;
};
/// Every thread of the process, a library's too.
std::vector<ThreadUse> threadsOfThisProcess();
```

```
main ── DeedLog, where the line asks for a trace
     ── ThreadSystem ── RoleTallies, one a kind of thread
     │               ├─ LockOrder
     │               └─ ThreadVitals of each thread, on its stack → its RoleTallies, LockOrder, DeedLog, ThreadSlot
     └─ FileSystem   ── one row a file                     its deeds go to the calling thread's ThreadVitals
Mutex → the ThreadSlot of the thread that holds it
the process ── ThreadSlot ×128                             read by other threads, and by the crash monitor
```

- **Always on.** A lock is tried first, and the clock is read only where it was taken. A lock nobody waits for costs
  about 3 ns more, on 15.
- **Tallies belong to a kind of thread, not to a thread.** So nothing is added up or cleaned up when one ends. Hands of
  one kind write the same numbers, which costs little, as a piece of work or a read is far longer than an addition.
- **A `Mutex` knows its holder from the lock to the unlock**, and through a `Condition`'s wait it has none. A
  `Condition` keeps the name of the thread that last notified. A `SharedMutex` held by readers knows no one.
- **A waiter reads its holder's time in calls before and after.** The difference is what it waited for the disk, also
  where the read began after the wait did.
- **Everything has a bound:** 64 kinds of thread with 48 rows each, 128 slots, 65,536 files. What goes past is added to
  a row called "others", and the report says so. A kind's rows are made when its first thread starts. A file's row is
  made at its first open, in room kept from the start, so no frame grows a table.
- **Who notes:** `Mutex`, `Condition` and `FileSystem` on their own. `runInParallel` notes its batches and turns,
  `Monitor::serve` its turns, `Job` its waits. The preparation, the navigator, the work queue and the physics have loops
  of their own and note theirs. A `WaitScope` goes round the card's timeline, the present, the kernels' future, the
  frame limiter, the chunk supply's wait, and the wait in `BudgetedObjectCache::getOrLoad` for another thread's load.
- **A queue's piece carries when it was asked for**: the texels', the cell reader's, the store's, the navigator's and
  the work queue's. A batch has no queue: its last piece waits for the others by design.
- **A read says what came from the drive.** It is asked with `RWF_NOWAIT` first, and what that leaves is read as now. A
  file system that does not know the flag is asked once. Linux alone.

### What is read from them

At the end of every place and session, beside memory and the card. Each thing is asked three questions, after Brendan
Gregg's [USE method](https://www.brendangregg.com/usemethod.html): how busy is it, what queues for it, what failed.

| of | vitals |
|---|---|
| the frame's thread | the four states and the time in calls, as rows with a median and a p99, so an A/B compares them |
| each kind of thread | how many, ran, ready without a CPU, idle share |
| each batch | the share of its hands' time that was work, and its longest turn *(new)*: one long piece keeps every other hand idle |
| each queue and pool | how long a piece lay in it: median, p99, worst; how often it was full *(new)* |
| each lock | how often it was taken already, how long, how much of that its holder spent at files |
| each file | opens, reads, bytes, **bytes over its size** (above 1, something was surely read again), from the drive, failures |
| the disk in all | how long opens and reads take, apart (on Windows an antivirus scans at the open); files open now and at most *(new)*; asks for files that are not there *(new)* |
| libraries' threads | how many, ran |
| the noting itself *(new)* | what found no room |

### Their flags

| flag | raised when | what it uncovers |
|---|---|---|
| `frame-waited` | the frame's thread waited over 1 ms for another of the game's threads | a lock held too long |
| `frame-crowded` | it was ready over 1 ms with no CPU | too many hands at once |
| `frame-unnamed` *(new)* | over 1 ms is left without a name | the driver, the heap, a page from disk |
| `frame-disk` | it reached the disk on a measured frame | loading not done ahead; a save that waits for the drive |
| `behind-idle` *(new)* | any thread waited over 1 ms for a lock held by one at idle priority | priority inversion |
| `behind-disk` *(new)* | any thread waited over 1 ms for a lock while its holder was at a file | one slow read that stops many threads |
| `opened-again` | one file was opened more than 16 times at a place | the next `Morrowind.esm` |
| `thread-in-play` *(new)* | a thread was started on a measured frame | a batch that should keep its hands |

- **All are signs.** A player's log names them only beside a slow frame, as their reason. A tour reports and ranks signs
  as it does costs, and fails on one only where the line says `--fail-on`.
- **Two more need no flag of their own** *(new)*. A disk that refused anything but "not there" is a claim of `check`, so
  the gate asks it too, and a tour reports it as it does every claim. Files left open join what the closing leg already
  compares with the first.
- **1 ms is an eighth of a frame at 120 Hz.** Shorter waits are in the vitals.
- **A wait for work is no delay**, so a hand that waits to be given some raises nothing, whoever gives it.
- **`behind-idle` matters already.** Three kinds of thread run at idle priority: the later kernels, the sound warmer
  and the audio device's watcher. A busy machine can stop one while it holds a lock.
  [Microsoft warns](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadpriority)
  of this for locks and for the heap, and the heap's own locks show only as `frame-unnamed`.

## Checks

- **Locks are always taken in one order** *(new)*. Where one thread takes A then B and another B then A, the game can
  hang. In the debug build a thread keeps the names of the locks it holds, `LockOrder` each pair it has seen, and a
  circle is an assert naming both. It fires when the two orders have been seen, without the hang, as
  [Linux's lockdep](https://docs.kernel.org/locking/lockdep-design.html) does. ThreadSanitizer sees the same lock
  objects, not the same kinds, and only in the runs made under it. Two locks of one name are not checked, and a lock
  only tried cannot hang.
- **A hang's report says what every thread waits for** *(new)*, for how long, and who holds it. The slots are the
  monitor's to read, beside the crash notes and as they are. 128 of 96 bytes fit what Crashpad carries in one piece.
- **The disk fails on purpose.** A test's work runs with its first call to the system failing, then the second, and so
  on until a run ends with no fault, as [SQLite does](https://www.sqlite.org/testing.html): once with that call alone
  failing, and once with all after it too. After each, the old file or the new one stands whole, and the failure was
  reported.

```cpp
// components/testing, in a test binary of its own, which puts its own `write`, `fsync`, `rename` and `pread` before
// libc's
enum class FailsAfter : std::uint8_t { Nothing, Everything };
class FailingDisk {
public:
    /// The `at`th call on a file under `folder` fails with `error`, and where `after` says so, every later one.
    FailingDisk(const std::filesystem::path& folder, std::uint64_t at, std::errc error, FailsAfter after);
    /// Whether the work reached that call: where not, the sweep is done.
    bool hasFailed() const;
};
```

It covers `writeWhole`, the content store, the navigator's tiles, the settings, the Lua storage and the preparation's
manifest. A save needs a world and the pipeline cache a card, so of those only the `writeWhole` under them is covered.

## Where it shows

- **The log and the crash report**, as above, in every session. At a session's end: the frame's times, each incident
  with its count, what grew, and the worst ten threads, locks and files.
- **A tour's findings.** `FindingKind` and `LogTally` go. Each kind is a `Flag` under its name of today, declared where
  it is raised, those of a flight in the harness. The tour takes what was raised after each frame and adds the leg, the
  place and what is expected; a finding with a figure is placed at its worst. `--fail-on` and the expected files know
  the names from the libraries' lists.
- **The harness's record** holds the figures, and the frame's rows in `Rtx::Timing`. The new rows are shares, so
  `describeStretches` leaves them out, and they close with the frame that arrives after (`FrameSpend::closedBy`).
  `bench --ab` compares them as it does the others. The record's version goes up.
- **A trace of the worst hitches** *(new)*, with `--trace=<folder>` on `bench` and `tour`: the two seconds before each
  of the eight longest frames, and the start as far back as the log reaches. `omw reads` tells from it which bytes were
  read twice or out of order.

## What the numbers decide

Nothing here is built by this proposal. Each waits for its number, and then is a change of its own.

| change | do it when | known today |
|---|---|---|
| an assert that the frame's thread reaches no file in play | `frame-disk` is raised on none of the three contents | 38% of the archive reads were its own |
| one pool for all computing | batches stand ready without a CPU for over a tenth of their time | the overlap costs a first start 0.14 s |
| work behind the game at low priority | `frame-crowded` is raised, and `behind-idle` is not | a frame never waited for an idle compile |
| the preparation reads in the disk's order | reads from the drive are over a tenth of its time | no number |
| one reader at a time on a hard disk | a record from such a machine shows reads slowing each other | btrfs does not say which drive a file is on, so it would go by the times |
| each zone's time in a played game | a player's slow frames wait for the card, and a bench shows the timestamps cost nothing | off in a played game |

## Decisions

- **One board, and the parts push to it.** Refused: a collector that asks each part, as
  [OpenTelemetry's callbacks](https://opentelemetry.io/docs/specs/otel/metrics/api/) do. It would read other threads'
  objects, and a crash would find only what it had last asked for.
- **Small lines in upstream's code are no reason to bend the design** *(user)*. A line that hands over the board, or
  that reports something where it happens, may go in, and is noted in `UPSTREAM.md`. One that changes what upstream's
  code does still waits for a yes. The files differ from upstream already, and the busiest one here, `worldimp.cpp`,
  only hands the board on.
- **`main` makes the board and it is passed down**, as the threads and the files are. Refused: one for the whole
  process, which hides who writes to it. The cost is an argument more wherever a test makes one of these parts.
- **`MemoryArbiter` writes the memory's figures**, as it reads them every second already, the heap's among them. That
  reading holds every thread that allocates, so nobody makes it twice.
- **A script's failure is raised where it is caught**, in `ScriptManager::run` and `ScriptsContainer::printError`, so it
  has the script's name. The handlers that run on every frame and those of events log for themselves today, and go
  through `printError` then. It is a sign, as the log line beside it is the fault.
- **The debug window keeps the log's listener**, and the board is counted into beside it. There is one listener today,
  and a tour takes it from the window.
- **The monitor writes text into the dump, not the block.** Then no second reader has to know the layout.
- **The board is not a place for everything.** It has headlines. An owner keeps its own tables, or the board would know
  what a lock, a texture and a script are.
- **No library for it.** What we need beyond a store into an array is the crash monitor's reading, which none has.
- **Three weights, and only two speak.** A log that reports every sign is one that nobody reads.
- **A flag is declared by whoever raises it**, not in one list: a closed list would have to be edited for each new part.
- **The board lies in the crash monitor's shared memory.** Refused: a Crashpad annotation, held to 20 KiB and lost with
  a killed game.
- **The crash notes and the threads' slots stay in the process's own memory**, as they must work before the monitor
  starts and after it is gone.
- **The game's stages keep the way they have** *(user)*. `engine.cpp` makes a `StageFigures` in place of the class that
  writes to OpenSceneGraph's statistics, and the stages report through `Debug::FrameStats` as now. Refused: each stage
  writing to the board itself, which touches the most places for the least gain; OpenSceneGraph's statistics switched on
  and read back, which allocate for every number on every frame.
- **The public issue carries all the board's words** *(user)*, the names of files, mods and scripts among them, as they
  lead to the cause. The player sees the text before sending it. The rule that it names no folder of the player's stays.
- **The `Watch` has a thread of its own**, so a hang is recorded too. The `MemoryArbiter` keeps its own second: it acts
  on what it reads, and this only tells.
- **One note for everything**, not a counter for locks, another for batches and a third for files. The tables, the
  flags and the trace read one thing. The disk's calls are labels and not kinds, so another user of the notes needs no
  change in them.
- **A `thread_local` finds them**, as nothing else can: `lock()` has no parameter. RocksDB keeps its
  [perf context](https://github.com/facebook/rocksdb/wiki/Perf-Context-and-IO-Stats-Context) the same way.
- **What a thread is at stands in a table of the process's own.** The crash monitor reads it from outside, as it does
  the crash notes. And some locks are static and outlive every `ThreadSystem`, so what they point to must too.
- **A label is its text, not its address.** Two files may name one lock, and the compiler need not merge their literals.
- **The thread's run time is read from its clock, and `schedstat` only for the time it stood ready.** That file's own
  run time lags while the thread runs.
- **Time without a CPU, not a count of hands.** A count says that there are 22 hands for 16 CPUs. The time says what it
  cost, and it includes the libraries' threads and other programs.
- **Upstream's work queue and physics note their work** *(user)*: a few lines in `workqueue.hpp`, `workqueue.cpp` and
  `mtphysics.cpp`, recorded in `UPSTREAM.md`. The queue loads cells ahead, and a job that lay in it too long is a cell
  that comes late. Upstream's locks and waits are noted with no change to its code.
- **The disk fails below the code, not in it.** Refused: a fault handed to `FileSystem`, which can only fail a write as
  a whole. What matters is a write that fails half way, and that is inside `Platform`. The cost: Linux alone, so
  Windows' own half of `writeWhole` stays untested, and no run under a sanitizer, which puts its own calls there.
- **The harness makes a second `FileSystem` for its own files**, so its reports and its samples of the card are not
  counted as the game's.
- **The frame's thread at the disk is reported, and asserted once the three contents are clean** *(user)*. In November,
  on the PBR content, the main thread made 38% of the archive reads as it put cells into the world
  (`docs/research/2026-11-15-content-reads-and-host-memory.md`), so an assert would end the debug build at the first
  cell not loaded ahead. Refused: an assert now, with a scope at each known place that permits it, as Chromium's
  [`ScopedAllowBlocking`](https://chromium.googlesource.com/chromium/src/+/HEAD/base/threading/thread_restrictions.h)
  does, which would put such scopes all over upstream's files.
- **A played game's log names the cause of a frame of 100 ms** *(user)*, so a player's "it stutters" arrives with its
  reason. Refused: the worst few at the end, which a session that crashes loses.
- **The `ThreadSystem` and the `FileSystem` do not know what a measured frame is**, nor what is too long. The
  `FrameJudge` does.
- **The trace is Chrome's JSON**, which [Perfetto opens](https://perfetto.dev/docs/getting-started/other-formats). It
  calls that format a legacy one, but it keeps the slices, arrows and names we need. Refused: Perfetto's own format,
  which needs its library or a writer for its encoding.
- **No stack for a wait.** It is slow to take. The names of the lock and of both threads say nearly as much, and
  `omw profile --offcpu` gives the stack where they do not.

## Order

One commit each, and the tree works after every one.

**The board**

1. **`Label` in place of `LockName`**, and threads named by it, as the board names things by it. No change in behavior.
2. **`components/vitals`**: figures, history, limits, incidents, the block. Tests: a figure read from a second mapping;
   a limit at its bound and just past it, for its time and a second less; a total judged by its rate; the 513th
   incident; a gap in the samples.
3. **`main` makes a board, and the crash monitor reads it**, for a crash, a hang and a kill, and so does `omw crash`.
   Tests: each of the three ends with the words in the log, on both systems; an issue too long loses the board's words
   before the summary's.
4. **The `Watch`**: the machine, and the lines in the log. Tests: a fault said once, a sign only beside a cost,
   `memory-out` at once, what was said already not again.
5. **The parts take the board**: first the rule above in `AGENTS.md`, then the constructors with one entry in
   `UPSTREAM.md`, then the figures and flags of each part, and the log's lines. Tests: a script that throws is raised by
   its name; physics with too much to do raises, and with enough time does not; the debug window still hears the log.
6. **The `FrameJudge`**, and flags in place of `FindingKind` and `LogTally`. Tests: today's tests of the watch and the
   table, on flags; the two expected files read as they are. One tour before and after names the same findings.
7. **The game's stages**, by `StageFigures`. Test: a stage's time reaches its figure, and another number does not.

**Threads and files**

8. **The notes**: `components/common/vitals`, with locks, conditions and `WaitScope`, and the `ThreadSystem`'s tallies.
   Tests: a held lock is noted once with its holder, a free one never; a `Condition`'s wait leaves no holder; the
   holder's time at a file; the spread's edges; each bound. `bench` before and after, no difference expected.
9. **The frame's four states**, as rows and in a slow frame's line, with the page faults. Tests: made times add up to
   the frame, and a stretch that ran in part is counted once.
10. **Turns, batches, queues and bounds**, upstream's two loops among them, and every thread of the process.
11. **The files' figures**, the harness's second `FileSystem`, and the claim of `check` that the disk refused nothing.
12. **The disk that fails**, and the tests that use it. What they find is fixed here. Needs no other step.
13. **Their flags**, and the expected files for the three contents. A test a flag: raised just past its limit, and not
    at it.
14. **The locks' order**, in the debug build.
15. **The waits in a hang's report**, and in `omw crash`.
16. **The trace**, and `omw reads`.

At the end: `./omw gate`, `repeat --pairs=10`, and one tour a content with the flags on. Its findings go to `ISSUES.md`,
the decisions to a new `docs/vitals.md` and to `docs/harness.md`, the list in `todo.md` goes, and so does this file.
