# What one cache of the land saves — 2027-01-02

Before and after the land stands under the caches' budget, in one cache that all of the game reads through
(`docs/memory.md`, The caches' budget). Vanilla Morrowind, release builds, on a high-end NVIDIA laptop GPU.

- **No land is read twice in a whole tour**: 4,040 looked for, none again, of 213,560 asks. They hold 63 MiB.
- **The navigation mesh's preparation reads a third of what it read**, builds the same tiles, and takes the same time.
- **The frames are the same** within what two tours of one build differ by.

## Read from storage

| | before | after |
|---|---|---|
| whole tour, `Morrowind.esm` | 824 MB | 237 MB |
| whole tour, `Bloodmoon.esm` | 64 MB | 27 MB |
| preparation of every other place, `Morrowind.esm` | 438 MB | 157 MB |
| preparation of every other place, `Bloodmoon.esm` | 49 MB | 18 MB |

Of the tour's 237 MB the harness reads about 86 for its map of the world, past the game's cache on purpose, and the
content's own reading at the start takes about 77.

## Time

The preparation, two builds that differ in the land's route alone, turn about, four runs each, in seconds:
10.28, 10.46, 10.42 and 10.48 before, 10.34, 10.45, 10.46 and 10.52 after. The files were in the system's cache, so a
slow disk is not in these numbers. Runs that were not taken in turn misled: two before gave 9.9 and 10.2, and four after,
taken later, 10.8 to 11.0. The rooms, which have no land, were slower by as much.

The tour's frames, the median of the places, in milliseconds, one tour before and two after:

| | before | after |
|---|---|---|
| land, median | 1.99 | 1.90, 1.94 |
| land, p99 | 10.63 | 10.33, 10.77 |
| rooms, median | 1.25 | 1.28, 1.32 |
| rooms, p99 | 1.75 | 1.67, 1.84 |

The process held 56 MiB more at the tour's end, less than the lands' own 63.

## What was not measured

The mod list, whose tour read 1.6 GB of `TR_Mainland.esm` before.
