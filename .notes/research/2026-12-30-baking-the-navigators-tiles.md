# Baking the navigator's tiles before play — 2026-12-30

What a bake before play costs, how much of what the game asks for it holds, and why it misses the rest. A high-end
laptop CPU (32 logical), the release build at `80ffbc79d7`, vanilla's three masters and the Fullrest Repack. The bake is
`openmw-navmeshtool --process-interior-cells=1`, with fixed lights added to it by a trial edit. The trace of every
tile's key and inputs, in the game and in the tool, was not committed. Other work ran on the machine throughout, so
times are upper bounds and two runs of one thing differ.

## Cost

| | tiles written | wall | CPU | on disk |
|---|---|---|---|---|
| vanilla, whole | 164,478 | 69 and 89 s | 2,038 s | 656 MiB |
| vanilla, interiors and arrivals | 47,479 | 17 s | 478 s | 192 MiB |
| Repack, whole | 539,178 | 270 s | 7,627 s | 2.2 GiB |
| Repack, interiors and arrivals | 202,450 | 89 s | 2,415 s | 845 MiB |
| vanilla, whole, a handheld | 164,478 | 398 s | 2,762 s | |
| vanilla, interiors and arrivals, a handheld | 47,479 | 93 s | 633 s | |

- **An arrival** is where a teleport door or a travel service leads outdoors: 1,304 in vanilla, 6,277 in the Repack.
  Around each are the tiles a wait stands on, nearer than five by the sum of the two axes. Together they are 22,625 of
  vanilla's 139,620 exterior tiles, and 88,871 of the Repack's 479,232. The landings of the intervention spells and the
  prison are not counted here.
- **A second bake that finds every tile stored** took 4.0 s on vanilla and 19.6 s on the Repack: it makes every key
  again. Vanilla's interiors and arrivals alone took 2.2 s. The handheld took 7.2 s for the whole and 5.2 s for the
  interiors and arrivals.
- **The peak** was 0.6 GiB on vanilla's second bake and 3.2 GiB on the Repack's, whose cold bake peaked at 3.6 GiB. The
  handheld's vanilla bakes peaked at 0.7 GiB.
- **Tiles around arrivals gathered from the nine cells an arrival loads** mean 4,140 cell loads for vanilla's 460
  arrival cells, and 15,489 for the Repack's 1,721.
- **The models a colliding record names** are 4,318 on vanilla and 30,397 on the Repack.
- **The disk holds nearly three times the payload** on vanilla, 656 MiB for 235: most tiles are smaller than a block.

## What the whole bake misses

Vanilla's whole tour (93 legs) over the tool's own store asked for 135,006 different tiles.

| tiles asked | asked | not in the bake |
|---|---|---|
| exterior, a cell they touch not loaded | 6,384 | 6,071 |
| exterior, every cell loaded | 123,805 | 7,403 |
| interior, the default size | 2,399 | 1,762 |
| interior, another size | 2,418 | 2,418 |

Each miss of a second flight put beside the tool's tile of the same place, input by input, with the lights in:

- **Interiors with water never match**: 1,456 of the 1,479 default-size misses differ in the water's cell position
  alone. The game says (0, 0); the tool passes the grid fields of an interior's record, which hold something else.
- **Open sea is not baked**: about 6,560 tiles touch a cell with no record. The game gives such a cell flat ground and
  water; the tool walks records alone.
- **Fixed lights are not baked**: 637 tiles. The game collides with a light that cannot be carried; the tool takes
  activators, containers, doors and statics.
- **2,781 tiles hold fewer objects in the game**: something standing in a cell not loaded reaches into the tile. Half
  lie within 301 units of a cell's edge.
- **Every person has the default size**, whatever the race (`Npc::adjustScale`), unless the content scales one. The
  other sizes indoors, 21 of them, are taken to be creatures'. Of 74 interiors visited, 27 held one or more.

## A tile at the loaded grid's edge

The game asks for every tile that touches a loaded cell, so the outer ring is built with one side missing and built
again when the next cell arrives. With only the tiles asked whose cells are all loaded, the tour's writes fell from
13,560 to 8,691, its worst frame from 916 to 423 ms and its longest wait from 591 to 305, one run each. The strip no
longer asked for starts 6,190 units from the player at the nearest; `actors processing range` is 7,168.

## In flight

The same tour over four stores. "Corrected" is a store holding all but what a corrected bake would lack: tiles with a
cell not loaded, creatures' sizes, and the 2,781 above.

| store | legs that showed the loading screen for tiles | the longest | worst frame | load average |
|---|---|---|---|---|
| empty | 18 | 2,484 ms | 3,163 ms | 38 |
| the tool's bake | 5 | 2,624 ms | 3,231 ms | 21 |
| corrected | 0 | 0 | 37 ms | 24 |
| corrected, again | 2 | 900 ms | 999 ms | 31 |

The load differs between rows, and the last two are one store: with the machine busy, what is left to play still shows.
Entering the 73 interiors the runs share took 56.6 s together over an empty store, 29.1 over the tool's and 15.0 over
one every tile of which had been played, an empty store's worst 12.1 s.

## The thread a wait stands on is an idle one

The navigator's worker lowers itself to the system's idle class (`MWSound::setCurrentThreadIdlePriority`, upstream's since
2021), and a frame that waits for a tile waits for that thread. Eighteen legs of vanilla's tour (1, 2 and 19 to 34, the
rooms), with the worker as it is and with it left at ordinary priority by a trial switch. "Busy" is one spinning thread
a logical CPU beside the game.

| store | machine | worker | loading screens for tiles | the longest | into a room, median and longest |
|---|---|---|---|---|---|
| full | busy | idle | 2 | 2,574 ms | 0.62, 7.01 s |
| full | busy | idle, again (11 legs in 150 s) | 2 | 6,474 ms | |
| full | busy | below normal, nice 5 | 0 | 0 | 0.75, 1.66 s |
| full | busy | below normal, nice 10 | 0 | 0 | 0.66, 1.86 s |
| full | busy | ordinary | 0 | 0 | 0.56, 1.15 s |
| full | busy | ordinary, again | 0 | 0 | 0.55, 0.86 s |
| full | quiet | idle | 0 | 0 | 0.17, 0.27 s |
| empty | quiet | idle | 2 | 181 ms | 0.27, 0.42 s |
| empty | quiet | ordinary | 2 | 181 ms | 0.28, 0.42 s |
| empty | busy | ordinary | 2 | 639 ms | 0.82, 1.72 s |
| empty | busy | below normal, nice 5 (12 legs in 120 s) | 2 | 2,433 ms | 0.88, 1.46 s |
| empty | busy | below normal, nice 10 (1 leg in 120 s) | 1 | 5,693 ms | |

On a handheld, quiet, legs 1, 2 and 19 to 22. Land figures are the two legs' median and p99:

| store | worker | leg 1, ms | leg 2, ms | the longest wait, ms | tiles built |
|---|---|---|---|---|---|
| empty | idle | 18.2, 125.0 | 22.4, 98.4 | 92 | 5,838 |
| empty | below normal, nice 5 | 18.1, 113.8 | 22.8, 84.2 | 76 | 5,937 |
| empty | ordinary | 18.1, 111.7 | 22.8, 83.5 | 92 | 5,962 |
| full | idle | 16.7, 33.6 | 21.2, 52.7 | 0 | 3,066 |
| full | idle, again | 16.7, 34.0 | 21.2, 59.0 | 0 | 3,087 |
| full | below normal, nice 5 | 17.2, 35.4 | 22.1, 55.6 | 0 | 3,551 |
| full | ordinary | 17.5, 36.9 | 22.1, 55.1 | 0 | 3,531 |
| full | ordinary, again | 17.3, 35.7 | 21.9, 55.5 | 0 | 3,593 |

- **Ordinary priority costs the handheld's median 0.6 to 0.9 ms in flight**, below normal the same, and nothing in the
  rooms. Some 500 more tiles are built on the way.
- **Waits of seconds are the idle class, not missing tiles**: they came over a full store with 0 and 3 tiles built. The
  Repack's leg 52 on a Windows desktop waited 7,082 ms with none written.
- **Below normal is enough over a full store** and falls behind over an empty one on a busy machine, one run each.
- **An empty store costs 0.11 s at the median** on entering a room on a quiet machine.
- **A Linux thread cannot leave the idle class** unless its `RLIMIT_NICE` allows it
  ([sched_setscheduler(2)](https://man7.org/linux/man-pages/man2/sched_setscheduler.2.html)), so raising the worker for
  the length of a wait is no fix there.
