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
