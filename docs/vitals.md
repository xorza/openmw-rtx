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
