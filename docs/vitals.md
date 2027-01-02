# Vitals: one place that knows how the game is doing

The game has one board (`components/vitals`). Every part writes its headline numbers there and raises a flag where
something is wrong. It is a flight recorder: always on, bounded, and read after the fact, as
[Java's](https://openjdk.org/jeps/328) is. **Nothing leaves the machine**, and it is not called telemetry for that
reason.

Three kinds of thing stand on it:

- **A figure** is one number: memory held, tiles waiting, the last frame's time. Its owner stores it when it has it.
- **An incident** is a flag that was raised about one thing: how often, how bad at worst, when first and last.
- **A limit** is a rule as data: this figure, past this bound, for this long, raises that flag.

## Decisions

- **One board, and the parts push to it.** Refused: a collector that asks each part, as
  [OpenTelemetry's callbacks](https://opentelemetry.io/docs/specs/otel/metrics/api/) do. It would read other threads'
  objects, and a crash would find only what it had last asked for.
- **The general part knows none of its users.** It names no renderer, no lock and no script. A new source adds a figure
  and a flag in its own files: a closed list of flags would have to be edited for each new part.
- **The board holds headlines, not tables.** An owner keeps its own rows for each lock, texture or script, or the board
  would know what each of them is.
- **Everything has a bound**, and the board says when one was met (`vitals-full`). Where the incidents are full, the row
  met longest ago gives way and its flag keeps the count, as the latest minutes are what a report is read for.
- **A second the game did not live is no incident.** Samples far apart mean that the machine slept or a debugger held
  the game, so nothing is judged across the gap.
- **A figure nobody has set is no number**, and no limit judges it. Nought would say that no memory is left.
- **The words name what a limit judges, and the memory that moved.** A time or a count moves by a tenth every second,
  and a report that listed those would hide the one that matters.
- **No library for it.** What it needs beyond a store into an array is to be read by another process, which none has.
- **`main` makes the board and it is passed down**, as the threads and the files are. Refused: one for the whole process,
  which hides who writes to it. The cost is an argument more wherever a test makes one of these parts.
- **The board lies in the memory shared with the crash monitor**, so the monitor reads it when the game is gone, even
  after a kill that no handler sees. Refused: a Crashpad annotation, held to 20 KiB and lost with a killed game.
- **Only the monitor formats and writes at a crash**, so a crashed process is asked for nothing. Java's recorder dumps
  from inside the crashed process, and [crashed again doing it](https://bugs.openjdk.org/browse/JDK-8249878).
- **The monitor writes text into the dump, not the block**, so no second reader has to know the layout.
- **The public issue carries all the board's words** *(user)*, the names of files, mods and scripts among them, as they
  lead to the cause. They stand last, so they are what is cut to fit. They name no folder of the player's: the home
  reads as `~`.
- **The crash notes and the threads' slots stay in the process's own memory**, as they have to work before the monitor
  starts and after it is gone.
- **The game's stages keep the way they have** *(user)*: they report through `Debug::FrameStats`, and `StageFigures`
  stands where upstream's class writes to OpenSceneGraph's statistics. Refused: each stage writing to the board, which
  touches the most of upstream's code for the least gain.
- **`MemoryArbiter` writes the memory's figures**, as it reads them every second already. Reading the heap's holds every
  thread that allocates, so nobody makes that reading twice.
- **A script's failure is raised where it is caught**, where its name is known. It is a sign, as the log line beside it
  is the fault.
- **The log speaks when a player would have noticed**, as
  [Google's SRE book](https://sre.google/sre-book/monitoring-distributed-systems/) advises: report symptoms, and keep
  causes to explain them. So there are three weights and only two speak. A fault or a cost is written, and a sign stands
  beside it or in a crash report. A log that told every sign would be read by nobody.
- **A frequent cost is told at once, and then the worst of each ten seconds.** Waiting out the ten seconds first would
  lose the line of a game that dies in them.
- **The `Watch` writes the log, not `raise`.** A flag raised about the log cannot call itself, and a thread that raises
  one never waits for the log's file.
- **The `Watch` has a thread of its own**, so a hang is recorded too. The `MemoryArbiter` keeps its own second: it acts on
  what it reads, and this only tells.
- **A frame is judged by one rule, in the game and in the harness** (`MWRender::FrameJudge`), so a tour and a player
  mean the same by a hitch. What is slow is the run's to say: over its step for a tour, 100 ms for a game somebody plays.
- **Worse is more, whatever the flag** (`Vitals::Met::mWorst`): a limit gives how far its figure went past the bound, so
  memory running low and a queue running long are kept and ranked alike. One that goes on is told again as it gets worse,
  counted no more times, or its reader would name it by the moment it was only just past.

## What threads wait for

A lock, a wait, a call to the disk and a piece of work are each noted in one shape (`Common::Deed`), by the thread it
happened to. What threads of one name noted is added up for that kind of thread (`Common::RoleTallies`).

- **One note for everything**, not a counter for locks, another for batches and a third for files. The tables, the flags
  and the reports read one thing.
- **Always on.** A lock is tried first and the clock is read only where it was taken, so a lock nobody waits for costs a
  store. Refused: a switch, which would be off in the session that hung.
- **A tally belongs to a kind of thread, not to a thread**, so nothing is added up when one ends. Hands of one kind write
  the same numbers, which costs little beside a wait or a piece of work.
- **A lock knows its holder from the lock to the unlock**, and a `Condition` who gave the last word. A wait names who it
  was for, or a report would say only that something was slow. Held by readers, or by one that may take it again, it
  knows no one.
- **Locks are taken in one order, and a build with asserts checks it by their names** (`Common::LockOrder`). Two orders
  hang only when two threads meet; the names show it as soon as both were seen, as
  [Linux's lockdep](https://docs.kernel.org/locking/lockdep-design.html) does. ThreadSanitizer knows the locks and not
  their kinds, and sees only the runs made under it. Two locks of one name are not checked: they may have an order of
  their own.
- **A name is its text, not its address** (`Common::Label`). Two files may name one lock, and the compiler need not merge
  their literals.
- **A `thread_local` finds a thread's own notes**, as `lock()` has no parameter to hand them by. RocksDB keeps its
  [perf context](https://github.com/facebook/rocksdb/wiki/Perf-Context-and-IO-Stats-Context) the same way.
- **No stack for a wait.** It is slow to take, and the names of the lock and of both threads say nearly as much.
  `omw profile --offcpu` gives the stack where they do not.
- **Time without a CPU, not a count of hands.** That there are 22 hands for 16 CPUs says nothing of what it cost, and
  leaves out the libraries' threads and other programs.
- **A hang's report says what every thread stands in**, for how long and who holds it (`Common::ThreadStand`). The names
  are copied into a table as a thread begins to wait, as the monitor reads it from another process, where an address says
  nothing. `omw crash` shows them from the summary in the dump, and no second reader knows the table's layout. A crash's
  report leaves them out: it is about the thread that crashed.
- **A waiter reads its holder's time in calls before and after.** The difference is what it waited for the disk, also
  where the read began after the wait did.
- **The threads' slots are the process's own table** (`Common::ThreadSlot`), so a lock may name one whose thread is gone.
- **A batch is noted once for each hand, by the thread that asked for it**, so the time of its pieces over its own is the
  share of the hands' time that was work. One long piece that leaves the other hands idle shows as a low share.
- **Work in a queue carries when it was asked for**, and a queue or a pool found at its bound is noted. A batch has no
  queue: its last piece waits for the others by design.
- **A place keeps what its threads came to, not the tallies**: the difference from the place before, cut down to counts,
  sums and a few percentiles (`Threads::UseReader`). The tallies of each place of a full tour would be over 100 MB.
- **Every thread of the process is read, a library's too**, from what the system says of it, as the driver's and the
  audio's threads take CPUs from ours.
- **A file is counted by its path, in the `FileSystem` that opened it**, and a call on it is noted to the thread that
  made it. So a file opened a thousand times shows as one row, and a frame that stood at a disk shows as the frame's.
- **A file read whole is no open.** Many opens say that a reader does not keep its file. Entries of the content store
  are read whole, and one is read as often as there are models of the same shape: 338 times in two legs of a tour on a
  large mod list, where no model's own file was read more than three times.
- **Not there is no failure.** A game asks whether a file is there by opening it. Everything else the system refuses is
  one, and `check` and a tour claim there was none (`disk-answers`). A file larger than its reader's bound is the file's
  fault.
- **A read says what it waited for**: it asks first for what stands in memory (`RWF_NOWAIT`) and reads the rest as
  before. Linux alone says this, and only of reads by position.
- **The harness has a `FileSystem` of its own**, so its reports and its samples of the card are no reads of the game's.
- **A worker that waits for work by its stop token notes nothing.** It stands in nobody's way.

## What state the frame's thread was in

- **Four states make the whole frame**: it ran, it was ready and no CPU was free, it stood in a wait or a call with a
  name, or it stood still and nothing says why. The last is what finds the faults nobody thought of: the driver's own
  locks, the heap's, a page fetched from a disk. They are rows beside the frame's stretches (`Rtx::Timing`), which an A/B
  compares like any other.
- **Only what stood still counts as named.** A thread that was woken still waits for a CPU, and a read from memory runs
  on one; counted whole, the same millisecond would be in two rows. So this thread reads its clocks at both ends of a
  named stretch, a microsecond each, and no other thread does.
- **Windows' cycles, not its times.** A thread's times move there in ticks of 15.6 ms, longer than a frame. It does not
  say how long a thread stood ready, so there that time is among the unnamed.
- **A slow frame says what it waited for**, who held it, and how much of that was spent at a file, so "it stutters" in a
  player's log arrives with its reason.
- **Standing still is a sign from a millisecond on** (`frame-waited`, `frame-crowded`, `frame-unnamed`), an eighth of a
  frame at 120 Hz, and reaching the disk is one at any length. None fails a tour: each is a reason for a slow frame, and
  a content may have good ones. Only a wait for another of the game's threads counts as `frame-waited`, as waiting for
  the card or for the limiter is how a frame is paced.
- **The frame's thread at the disk is reported, and asserted once the contents are clean** *(user)*. An assert now would
  end the debug build at the first model not loaded ahead. Refused: an assert with a scope at each place that may, as
  Chromium's [`ScopedAllowBlocking`](https://chromium.googlesource.com/chromium/src/+/HEAD/base/threading/thread_restrictions.h)
  does, which would put such scopes all over upstream's files.
- **What leads up to the first frame that is judged is not**: it was spent behind a loading screen or between two legs.

## A trace of a run

- **The tallies say how long and how often, a trace says when**: `--trace=<folder>` on `bench` and `tour` writes what
  every thread did before each of the longest frames, and from the start to the first measured one. Off otherwise, as
  its log takes 100 MB.
- **The log is read between two stops**, so that no measured frame pays for it. It has to reach back over a whole stop;
  where it does not, the trace says that it is cut.
- **Chrome's JSON**, which [Perfetto opens](https://perfetto.dev/docs/getting-started/other-formats). It calls the
  format a legacy one, but it keeps the slices and the names we need. Refused: Perfetto's own format, which needs its
  library or a writer for its encoding; and arrows from a waiter to its holder, as a note names the kind of thread and
  not the thread.
- **`omw reads` tells the reads of a trace**: what was read twice, and what out of order.
