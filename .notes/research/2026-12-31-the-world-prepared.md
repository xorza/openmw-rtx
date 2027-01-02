# The world's navigation mesh, prepared before play

What the preparation on the loading screen costs, and what is left for play to build. The release build at
`2e3e421d46`, every tile store empty at the start. The laptop is a high-end one of 32 logical CPUs, of which the harness
gives the preparation 15 threads; the handheld has 8 and gives it 7. A Windows desktop was not measured, as its game
was in use. The trial this is held against is in `2026-12-30-baking-the-navigators-tiles.md`.

## What it costs

| | places | built | wall | on disk | peak memory |
|---|---|---|---|---|---|
| vanilla, laptop | 3,130 | 3,126 | 124 s | 237 MB | 1.0 GiB |
| vanilla, handheld | 3,130 | 3,126 | 527 s | 242 MB | 0.7 GiB |
| Fullrest Repack, laptop | 11,431 | 11,143 | 516 s | about 1.1 GB | 3.1 GiB |

- **A start whose files are unchanged reads the index and builds nothing**: 0.01 s on vanilla, 0.08 s on the Repack.
- **A start with changed content makes every key again**: 2.3 s on vanilla, 18.8 s on the Repack, and then the places
  that changed.
- **The trial's whole vanilla took 656 MiB** as a file a tile, and 398 s on the handheld with 8 threads and a person's
  size alone.

## What play still builds

Vanilla's whole tour, 93 legs, over a store of that preparation alone. 1,023 checks were asked, and none failed.

| | tiles asked | built |
|---|---|---|
| 74 rooms | 4,892 | 5 |
| 19 legs over land | 155,244 | 9,926 |

The five in rooms are in three of them, and one of those was followed: a script there switches off two sacks and a
person as the room is entered.

The tiles built on land, over the same 19 legs flown with a trace of each one that was not committed:

| why | tiles |
|---|---|
| it touches a cell that is not loaded | 6,978 |
| it lies in open sea, more than a cell from any the content names | 696 |
| it holds fewer triangles than the preparation gave it | 1,778 |

Of the last row, 1,693 were built in a second flight too, and each was put beside the preparation's, triangle by
triangle. **Play never had one the preparation lacked.** Where the missing ones lie:

| | tiles |
|---|---|
| out of the loaded cells, so of an object whose cell is not loaded | 831 |
| within 1,000 units of their edge | 639 |
| further in, within 1,600 units of something a script switched off | 158 |
| further in, by an iceberg several thousand units wide that a script takes away | 10 |
| 1,016 to 2,215 units from the edge, with nothing switched off near | 55 |

The second row and the last are taken to be objects of cells not loaded as well, as a large one reaches that far. They
were not followed to the object.

**The handheld's flight is what the trial's was over a full store**: leg 1 at 16.4 ms median and 34.1 ms p99 with 786
of 7,085 tiles built, and 16.3 and 30.5 ms flown again with 165 built. The trial had 16.7 to 17.5 and 33.6 to 36.9.

## What a player waits for

Entering a room waits for the tiles about the player, which are now read. The same 18 legs as the trial's table of the
busy machine, one spinning thread a logical CPU beside the game, and the whole tour on a quiet one:

| | waits | the longest |
|---|---|---|
| quiet, 93 legs | 75 | 12 ms |
| busy, 18 legs | 15 | 39 ms |
| busy, again | 15 | 36 ms |
| busy, again | 15 | 25 ms |

The trial's longest on the busy machine were 639 ms over an empty store at today's priority, and 2.6 s and 6.5 s over a
full one with the navigator's thread lowered.
