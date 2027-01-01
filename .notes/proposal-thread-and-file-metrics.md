# Proposal: what the threads and files say of themselves

Needs `proposal-threads-and-files.md` done. Then every lock has a name, every thread comes from one object and every
file from another, and all three still keep silent. This makes them say what they do, and turns what they say into
**vitals**, read at every place, and **red flags**, raised on their own.

The costs are in `docs/research/2027-01-02-what-noting-a-wait-costs.md`. What goes past the list in `todo.md` is marked
*(new)*.

## What is wrong

- **A slow frame does not say why.** A hitch says `update 14.5`. It cannot say that 12 of those were a wait for a lock
  that a loader held while it read a file.
- **Problems hide while they are small.** A file opened 11,406 times was found by chance, with `strace`. Nothing would
  tell us of the next one.
- **Failures of the disk are untested.** The code handles them, and no test makes them happen.

## The idea: every millisecond of the frame's thread has a name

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

## One kind of note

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
  a row called "others", and the report says so. A kind's rows are made when its first thread starts. A
  file's row is made at its first open, in room kept from the start, so no frame grows a table.
- **Who notes:** `Mutex`, `Condition` and `FileSystem` on their own. `runInParallel` notes its batches and turns,
  `Monitor::serve` its turns, `Job` its waits. The preparation, the navigator, the work queue and the
  physics have loops of their own and note theirs. A `WaitScope` goes round the card's timeline, the present, the
  kernels' future, the frame limiter, the chunk supply's wait, and the wait in `BudgetedObjectCache::getOrLoad` for
  another thread's load.
- **A queue's piece carries when it was asked for**: the texels', the cell reader's, the store's, the navigator's and
  the work queue's. A batch has no queue: its last piece waits for the others by design.
- **A read says what came from the drive.** It is asked with `RWF_NOWAIT` first, and what that leaves is read as now. A
  file system that does not know the flag is asked once. Linux alone.

## Vitals

Read at the end of every place, beside memory and the card. Each thing is asked three questions, after Brendan Gregg's
[USE method](https://www.brendangregg.com/usemethod.html): how busy is it, what queues for it, what failed.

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

## Red flags

Each is a finding of the tour, so it names its place, its lock or file, and its worst case. What a content is known to
do goes into `files/rtx/expected/`, as today.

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

- **All are costs**: reported, ranked, and failing a run only where the line says `--fail-on`.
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

- **A hitch names its cause:** `update 14.5: waited 12.1 for "object cache", held by "work queue", 11.8 of it at a
  file`.
- **The harness's record** holds the vitals, in `Counters` and as rows of `Rtx::Timing`. The new rows are shares, so
  `describeStretches` leaves them out, and they close with the frame that arrives after (`FrameSpend::closedBy`).
  `bench --ab` compares them as it does the others. The record's version goes up.
- **The report** ends with three short tables: threads, locks, files, the worst ten of each.
- **The log of a played session** gets the same at its end, beside its frame times, so a player's report carries it.
- **A played game logs what a very slow frame waited for** *(new)*: from 100 ms, the worst of each ten seconds, loading
  screens left out. `RtxRenderer` writes it, as it writes the session's frame times.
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

## Decisions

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
- **The harness raises findings, not log warnings**, as a finding is counted, placed and compared.
- **A played game's log names the cause of a frame of 100 ms** *(user)*, so a player's "it stutters" arrives with its
  reason. Refused: the worst few at the end, which a session that crashes loses.
- **The `ThreadSystem` and the `FileSystem` do not know what a measured frame is**, nor what is too long. The harness
  does.
- **The trace is Chrome's JSON**, which [Perfetto opens](https://perfetto.dev/docs/getting-started/other-formats). It
  calls that format a legacy one, but it keeps the slices, arrows and names we need. Refused: Perfetto's own format,
  which needs its library or a writer for its encoding.
- **No stack for a wait.** It is slow to take. The names of the lock and of both threads say nearly as much, and
  `omw profile --offcpu` gives the stack where they do not.

## Order

One commit each, and the tree works after every one.

1. **`Label` in place of `LockName`**, threads and batches named by it, and the harness's second `FileSystem`. No change
   in behavior.
2. **The notes**: `components/common/vitals`, with locks, conditions and `WaitScope`, and the `ThreadSystem`'s tallies.
   Tests: a held lock is noted once with its holder, a free one never; a `Condition`'s wait leaves no holder; the
   holder's time at a file; the spread's edges; each bound. `bench` before and after, no difference expected.
3. **The frame's four states**, as rows, in a hitch's line and in the played game's log. Tests: made times add up to
   the frame, and a stretch that ran in part is counted once.
4. **Turns, batches, queues and bounds**, upstream's two loops among them, and every thread of the process.
5. **The files' figures**, and the claim of `check` that the disk refused nothing.
6. **The disk that fails**, and the tests that use it. What they find is fixed here. Needs no other step.
7. **The red flags**, and the expected files for the three contents. A test a flag: raised just past its limit, and not
   at it.
8. **The locks' order**, in the debug build.
9. **The waits in a hang's report**, and in `omw crash`.
10. **The trace**, and `omw reads`.

At the end: `./omw gate`, `repeat --pairs=10`, and one tour a content with the flags on. Its findings go to `ISSUES.md`,
the decisions to `docs/architecture.md` and `docs/harness.md`, the list in `todo.md` goes, and so does this file.
