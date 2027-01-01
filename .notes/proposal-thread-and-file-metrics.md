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

A thread is always in one of four states, and their sum is the clock:

| state | read from |
|---|---|
| it ran | the thread's CPU time |
| it was ready, and no CPU was free | Linux's `schedstat`; Windows does not say |
| it waited for something we named | the notes below |
| it stood still for a reason nobody named *(new)* | what is left over |

**The last row is the detector of hidden issues.** It holds the driver's own locks, the heap's, and pages fetched from
disk. The frame's figures already work this way: a row that does not close is a stretch nobody has named. Reading all
this takes under a microsecond a frame.

## One kind of note

Each thread has a record of its own. Whatever it does that may take time, it notes there.

```cpp
// components/common/vitals
namespace Common {
/// What a report calls a thing. `LockName`, renamed: locks, threads and batches are named by one type.
class Label;

enum class Doing : std::uint8_t {
    Lock,       // waited for a lock another thread held
    Wait,       // waited to be told something
    Turn,       // did one piece of work
    Queued,     // what a piece of work lay waiting before its turn
    Full,       // found a queue or a pool at its bound
    Open, Read, Write, Sync, Ask,   // the disk; Ask is a stat or a listing
};

/// The thread a wait was for, as it stood when the wait began.
struct Other {
    Label mWho;
    bool mIsIdle;                   // it runs at idle priority
    std::optional<Doing> mWasAt;    // what it was noting itself: a read, a wait of its own
};

struct FilePlace {
    std::uint32_t mFile;            // its row in the `FileSystem`
    std::uint64_t mOffset;
};

struct Deed {
    Doing mDoing;
    Label mLabel;
    std::chrono::steady_clock::time_point mBegan;
    std::chrono::nanoseconds mTook;
    std::uint64_t mBytes = 0;
    std::optional<Other> mBy;       // who held the lock or gave the word, where known
    std::optional<FilePlace> mPlace;
};

/// How often, how long in all, how many bytes, and how the times spread. Only grows, so two readings' difference is
/// what a place spent.
struct Tally {
    std::uint64_t mCount, mBytes;
    std::chrono::nanoseconds mSum;
    TimeSpread mSpread;     // 16 steps to each doubling: a percentile is at most 6.25% high
};

/// What a frame is measured by: its thread's sums since the last frame, and its longest wait.
struct FrameShare {
    std::chrono::nanoseconds mRan, mWaited, mDisk;
    std::optional<std::chrono::nanoseconds> mReady;     // ready and without a CPU, where the system says
    std::optional<Deed> mLongest;
};

/// Written by its own thread alone and read by any.
class ThreadRecord {
public:
    void note(const Deed& deed);
    /// Its own thread's to call, once a frame.
    FrameShare takeFrameShare();
};

/// The calling thread's, or null on a thread a library started.
ThreadRecord* recordOfThisThread();

/// A wait that is not for a `Mutex` or a `Condition`: the card, a job's end, the frame limiter.
class WaitScope {
public:
    explicit WaitScope(Label what);
};
} // namespace Common

// components/threads
struct RoleFigures {
    Label mRole;
    std::uint32_t mAlive, mStarted;
    std::vector<std::pair<std::pair<Doing, Label>, Tally>> mRows;
};
class ThreadSystem {
    /// Every kind of thread, by name: the ones that run and the ones that ended, added together.
    void read(std::vector<RoleFigures>& into) const;
};

// components/disk
struct FileFigures {
    std::filesystem::path mPath;
    std::uint64_t mSize;
    Tally mOpens, mReads, mWrites;
    std::uint64_t mFromDrive;       // of the reads, those memory did not answer
    std::uint64_t mFailures;
};
/// The `mAt`th operation fails, or it and all after it.
struct Fault {
    enum class Kind : std::uint8_t { Error, NoSpace, CutShort, Gone };
    std::uint64_t mAt;
    Kind mKind;
    bool mAndAllAfter;
};
class FileSystem {
    /// With `fault`, the operation it names fails: for a test.
    explicit FileSystem(std::optional<Fault> fault = std::nullopt);
    void read(std::vector<FileFigures>& into) const;
};

// components/platform: every thread of the process, a library's too
struct ThreadUse {
    std::uint64_t mId;
    std::string mName;
    std::chrono::nanoseconds mRan;
    std::optional<std::chrono::nanoseconds> mReady;     // ready and without a CPU
};
std::vector<ThreadUse> threadsOfThisProcess();
```

- **Always on.** A lock is tried first, and the clock is read only where it was taken. A lock nobody waits for costs
  about 3 ns more, on 15.
- **The record is found through a `thread_local`**, which the rules allow only where nothing else can carry it. Here
  nothing can: `lock()` has no parameter. RocksDB keeps its
  [perf context](https://github.com/facebook/rocksdb/wiki/Perf-Context-and-IO-Stats-Context) the same way.
  The `ThreadSystem` owns the records and sets the pointer, so two tests still have one each.
- **Who was waited for:** a `Mutex` points to the record of the thread that holds it until it is unlocked, a `Condition`
  keeps the name of the one that last notified. So a waiter also sees that the holder is idle, or is reading a file.
  Behind a `SharedMutex` held by readers it knows no one.
- **Everything has a bound:** 48 rows a record, 256 records at once, 65,536 files. What goes past is added to a row
  called "others", and the report says so.
- **A batch notes its own turns.** `runInParallel`, `Monitor::serve` and `Job` do it for their callers. The work queue,
  the preparation, the navigator and the physics have loops of their own and note theirs.
- **A read says whether the drive was touched.** It is asked with `RWF_NOWAIT` first. Linux alone.

## Vitals

Read at the end of every place, beside memory and the card. Each thing is asked three questions, after Brendan Gregg's
[USE method](https://www.brendangregg.com/usemethod.html): how busy is it, what queues for it, what failed.

| of | vitals |
|---|---|
| the frame's thread | the four states, as rows with a median and a p99, so an A/B compares them; the disk's share |
| each kind of thread | how many, ran, ready without a CPU, idle share |
| each batch | wait before a turn and length of a turn: median, p99, worst; **how much of the batch its longest piece was** *(new)*, as one long piece keeps every other hand idle |
| each lock | how often it was taken already, how long, who held it most |
| each queue and pool *(new)* | how often it was full |
| each file | opens, reads, bytes, **bytes over its size** (above 1, something was surely read again), drive or memory, failures |
| the disk in all | size of reads, opens apart from reads (on Windows an antivirus scans at the open), files open now and at most *(new)*, asks for files that are not there *(new)* |
| libraries' threads | how many, ran |
| the noting itself *(new)* | rows and notes that found no room |

## Red flags

Each is a finding of the tour, so it names its place, its lock or file, and its worst case. What a content is known to
do goes into `files/rtx/expected/`, as today. So the list of known faults can only shrink.

| flag | raised when | what it uncovers |
|---|---|---|
| `frame-waited` | the frame's thread waited over 1 ms for another thread | a lock held too long |
| `frame-crowded` | it was ready over 1 ms with no CPU | too many hands at once |
| `frame-unnamed` *(new)* | over 1 ms is left without a name | the driver, the heap, a page from disk |
| `frame-disk` | it opened, read or wrote a file on a measured frame | loading that was not done ahead |
| `frame-sync` *(new)* | it waited for a write to reach the drive | a save or a setting on the frame |
| `waited-on-idle` *(new)* | any thread waited over 1 ms for one at idle priority | priority inversion |
| `disk-under-lock` *(new)* | a thread waited over 1 ms for a lock whose holder was at a file | one slow read that stops many threads |
| `opened-again` | one file was opened more than 16 times at a place | the next `Morrowind.esm` |
| `thread-in-play` *(new)* | a thread was started on a measured frame | a batch that should keep its hands |
| `disk-failed` | the system refused anything but "not there" | an error somebody swallowed |
| `files-left-open` *(new)* | the closing leg ends with more open than the first | a leak |

- **`disk-failed` is a fault and fails the run.** The others are costs: reported, ranked, and failing only where the
  line says `--fail-on`. Each moves into `check` once the vanilla content is clean of it.
- **1 ms is an eighth of a frame at 120 Hz.** Shorter waits are in the vitals.
- **`waited-on-idle` matters already.** Three kinds of thread run at idle priority: the later kernels, the sound warmer
  and the audio device's watcher. A busy machine can stop one while it holds a lock.
  [Microsoft warns](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadpriority)
  of this for locks and for the heap, and the heap's own locks show only as `frame-unnamed`.

## Checks

- **Locks are always taken in one order** *(new)*. Where one thread takes A then B and another B then A, the game can
  hang, perhaps once a year. In the debug build each lock notes which were held before it, by name, and a circle is an
  assert naming both. It fires when the two orders have been seen, without the hang, as
  [Linux's lockdep](https://docs.kernel.org/locking/lockdep-design.html) does. ThreadSanitizer sees the same lock
  objects, not the same kinds, and only in the runs made under it. Two locks of one name are not checked.
- **A hang's report says what every thread waits for** *(new)*, for how long, and who holds it. Before it blocks, a
  thread writes that into a fixed table, which the crash monitor reads as it reads the crash notes.
- **The disk fails on purpose.** `Fault` says which operation fails, and how: an error, a full disk, a read cut short,
  a file gone. A test runs its work with the first operation failing, then the second, and so on until a run ends with
  no fault, as [SQLite does](https://www.sqlite.org/testing.html). After each, the old file or the new one must stand
  whole, and the failure must have been reported. For the content store, the settings, the saves, the Lua storage, the
  preparation's manifest and the pipeline cache.

## Where it shows

- **A hitch names its cause:** `update 14.5: waited 12.1 for "object cache", held by "work queue", which read
  "Morrowind.bsa"`.
- **The harness's record** holds the vitals, in `Counters` and the frame's rows. `bench --ab` compares the rows as it
  does the others. The record's version goes up.
- **The report** ends with three short tables: threads, locks, files, the worst ten of each.
- **The log of a played session** gets the same at its end, beside its frame times, so a player's report carries it.
- **A trace around each of the worst hitches** *(new)*, with `--trace=<folder>`: each thread keeps its last notes, and a
  hitch writes the two seconds before it. The start is written whole. At most eight hitches, the worst. `omw reads`
  tells from the start's trace which bytes were read twice, by two threads at once, or out of order.

The trace is Chrome's JSON, which [Perfetto opens](https://perfetto.dev/docs/getting-started/other-formats). Perfetto
calls that format a legacy one and recommends its own, but it keeps what we need: slices, arrows and thread names.
Its own format would need its library or a writer for its encoding.

## What the numbers decide

Nothing here is built by this proposal. Each waits for its number, and then is a proposal of its own.

| change | do it when | known today |
|---|---|---|
| one pool for all computing | batches stand ready without a CPU for over a tenth of their time | the overlap costs a first start 0.14 s |
| work behind the game at low priority | `frame-crowded` is raised, and `waited-on-idle` is not | a frame never waited for an idle compile |
| the preparation reads in the disk's order | reads from the drive are over a tenth of its time | no number |
| one reader at a time on a hard disk | a record from such a machine shows reads slowing each other | btrfs cannot even say which kind of drive it is, so it would go by the times |
| a cache that loads an entry once for two threads | `omw reads` shows it still happens | 2,496 such reads in 75 s (`docs/research/2026-11-15-content-reads-and-host-memory.md`) |

## Decisions

- **One note for everything**, not a counter for locks, another for batches and a third for files. The tables, the
  flags and the trace then read one thing, and a new kind of wait is one line.
- **Time waited for a CPU, not a count of hands.** A count says that there are 22 hands for 16 CPUs. The time says
  what it cost, and it includes the libraries' threads and other programs.
- **Findings, not log warnings.** A warning in a log is read by nobody, where a finding is counted, placed and compared.
- **The ThreadSystem and the FileSystem know no frame.** What is a measured frame, and what is too long, is the
  harness's to say.
- **No Tracy, no Perfetto library.** Each is a dependency, and would hold the names, not find the flags.
- **No stack for a wait.** It is slow to take. The names of the lock and of both threads say nearly as much, and
  `omw profile --offcpu` gives the stack where they do not.

## Decide

- **Is the frame's thread stopped by an assert when it touches the disk, or is it reported?** `todo.md` asks for an
  assert. In November, on the PBR content, 38% of
  the archive reads were made by the main thread as it put a cell into the world, so an
  assert would end the debug build at the first cell that was not loaded ahead.
  - **Report it now, and assert once it is clean** *(my pick)*. Costs nothing today, and the flag says what is left.
  - Assert now, with a scope that permits it at each known place, as Chromium's
    [`ScopedAllowBlocking`](https://chromium.googlesource.com/chromium/src/+/HEAD/base/threading/thread_restrictions.h)
    does. New cases are stopped at once, at the price of such scopes in upstream's files.
- **Does a played game write a line to its log for a very slow frame?** At 100 ms and more, at most one in ten seconds,
  with its cause as above.
  - **Yes** *(my pick)*: a player's "it stutters" then arrives with the reason.
  - No: the log stays shorter, and only the summary at the end tells.

## Order

One commit each, and the tree works after every one.

1. **`Label` in place of `LockName`**, and threads named by it and a number. No change in behavior.
2. **The records**: locks, conditions and `WaitScope` note, the `ThreadSystem` keeps. Tests: a held lock is noted once
   with its holder, a free one never; the spread's edges; the bounds. `bench` before and after, no difference expected.
3. **The frame's four states**, as rows and in a hitch's line. Test: made times add up to the frame.
4. **Turns, queues and bounds**, and every thread of the process.
5. **The files' figures.**
6. **The disk that fails**, and the tests that use it. What they find is fixed here.
7. **The red flags**, and the expected files for the three contents. A test a flag: raised just past its limit, and not
   at it.
8. **The locks' order**, in the debug build.
9. **The waits in a hang's report.**
10. **The trace**, and `omw reads`.

Steps 5 and 6 need only steps 1 and 2. Step 7 can run in CI, which has no card, once the harness runs without
one.

At the end: `./omw gate`, `repeat --pairs=10`, and one tour a content with the flags on. Its findings go to `ISSUES.md`,
the decisions to `docs/architecture.md` and `docs/harness.md`, the list in `todo.md` goes, and so does this file.
