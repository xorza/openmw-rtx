# What a start and a load cost

Where the time goes from launch to the first video, and from asking for a save to playing it. The release build at
`027f793dd4`, on a high-end laptop, every store already filled and the sound off. The large mod list is the Morrowind
Fullrest Repack: 12 content files of 518 MB, 15,244 cells, 3,149,973 references.

Every start carries about 0.13 s of the hidden display it was taken on, whose desktop portal starts with the game. On a
player's desktop the same question takes 6 ms.

## Today, and a trial of the proposal

Seconds from launch, the median. The trial is a throwaway build, not the code as it would land. Its table of reference
counts, cells and keys and its list of the scripts' writes came out the same as today's, line for line, on both
contents: 59,528 and 3,044 lines on the Repack, 11,742 and 272 on vanilla.

| | runs | today | trial |
|---|---|---|---|
| Repack, to the first video | 5 | 3.45 | 1.99 |
| Repack, file cache emptied | 2 | 3.64 | 2.13 |
| Repack, New Game's intro from launch | 3 | 3.62 | 2.17 |
| Repack, straight into a save | 3 | 4.39 | 2.81 |
| vanilla, to the first video | 5 | 0.79 | 0.60 |
| vanilla, file cache emptied | 2 | 0.91 | 0.66 |
| vanilla, straight into a save | 3 | 0.93 | 0.75 |

The file cache was emptied file by file, so names and folders stayed cached: a start after a reboot is slower than these
by an amount not measured. New Game from vanilla's menu takes 0.09 s to its intro.

A first start is another matter and is not measured here: it prepares the content and the navigation mesh for minutes
(`2026-12-31-the-world-prepared.md`).

## Where the Repack's 3.45 s go

| step | today | trial |
|---|---|---|
| window, device and upscaler, to the first picture | 0.78 | 0.94, beside the content |
| interface | 0.18 | 0.06 |
| content files read | 0.87 | from 0.33 to 1.31, beside the two above |
| references counted, scripts and stores set up | 1.01 | 0.39 |
| renderer's content and navigation looked up | 0.06 | 0.08 |
| scripts searched for what they enable | 0.36 | 0.13 |
| menu to the first video | 0.19 | 0.08 |

- **Every reference is read twice.** The second reading, for the counts, takes 0.85 s. A bare loop over the same bytes
  that keeps the number, name and key of each takes 0.10 s on one thread.
- **0.63 s is `std::istream::read`**, called for each field of four bytes.
- **0.27 s is the script scanner**, over every script and dialogue result that holds a dot.
- **0.12 s is MyGUI sorting the local map's children again** at each tile added to it.

## Adding a mod that holds only scripts

The Repack with one `.omwscripts` file added spent 19.6 s on "Preparing navigation" at its next start, and built no tile
of its 11,431 places. The trial, whose key leaves such files out, spent none.

## A save

Loaded in play, over and over, from asking to standing in the cell:

| | today | trial |
|---|---|---|
| Repack, 9.4 MB, 2,145 cells | 0.58 s | 0.56 s |
| vanilla, 1.6 MB, 312 cells | 0.12 s | 0.11 s |

The first load of a session takes about 0.1 s more on the Repack. Of the trial's 535 ms there, by sampling twelve loads:

| | ms |
|---|---|
| the saved cells' references read from the content files | 235 |
| the save's own changes laid over them | 139 |
| the world before it taken down | 59 |
| the global map's picture unpacked | 35 |
| the rest | 67 |

Three ideas, each added to the trial before it, in runs of their own. The median of five loads after the first:

| | Repack |
|---|---|
| the trial of the start | 0.568 s |
| a cell with no saved object is not built | 0.409 s |
| a saved object is found by its number in a map | 0.397 s |
| the references come from memory | 0.359 s |

Vanilla went from 0.105 to 0.094 s with all three, which is inside the spread. The world after such a load was not held
against today's.

What the saves hold:

| | cells | with no object and no move | objects | moves |
|---|---|---|---|---|
| Repack | 2,145 | 1,127 | 29,463 | 10 |
| vanilla | 312 | 133 | 5,017 | 30 |

## A table of every reference

Counted and timed by a program of its own over the files, not in the game.

| | Repack, without its grass | vanilla |
|---|---|---|
| references | 2,282,204 | 357,692 |
| their cells' bytes in the files | 186 MB | 27 MB |
| rows of 56 bytes | 122 MB | 19 MB |
| references with a field past name, place and scale | 435,280 | 49,598 |
| different sets of such fields | 47,099 | 7,668 |

Every reference, the grass among them, was decoded into rows in 0.20 s on one thread, and a walk over all rows took
7 ms.

What several files write, on the Repack: 15,257 references are written by more than one record, 955 of them under
another name, 1,467 deleted last. 228 are moved, 35 of those deleted by the move. None is moved in or into a room, into
a cell no file records, or written plainly by a later file. No name goes past ASCII. Vanilla has no such reference at
all.

## Tried without a gain

The navigation mesh's walk after a change of content, on the Repack: 18.9 s with every cell's references in memory and
no lock on the readers, and 18.9 s without. The threads spend it gathering geometry.


A table of 4,096 recent names in the reader, before the shared table of names: 1.98 s against 2.00 s to the first video,
0.555 s against 0.565 s for a save. That is inside the spread of the runs.

## As it landed

2027-01-01, the same laptop, display and contents, by the same tool, the median. The first column is today's of the
tables above.

| | runs | before | landed |
|---|---|---|---|
| Repack, to the first video | 5 | 3.45 | 2.00 |
| Repack, New Game's intro from launch | 3 | 3.62 | 2.14 |
| Repack, straight into a save | 3 | 4.39 | 2.39 |
| vanilla, to the first video | 5 | 0.79 | 0.60 |
| vanilla, straight into a save | 3 | 0.93 | 0.71 |

A save loaded in play, over and over, the median of the loads after the first, the builds in turn, twice:

| | before the table | landed |
|---|---|---|
| Repack | 0.59 | 0.28 |
| vanilla | 0.10 | 0.08 |

Loaded and saved again, every saved cell held the same bytes as from the build before the table, but for the cells about
the player, which differ between two runs of one build too. On the Repack that is 2,144 of 2,145 cells, on vanilla 306
of 312.

A start of each content under the thread sanitizer reported races inside the graphics driver alone, and none on the
thread that reads the content.
