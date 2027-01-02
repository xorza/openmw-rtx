# What letting cells go changes — 2027-01-02

Whole tours before and after a cell's references are let go of (`docs/memory.md`, A cell's references). Release builds,
800x600, `tour --every=1`, on a high-end NVIDIA laptop GPU, each cap the process's own with no swap.

- **The mod list's whole tour finishes in 4 GiB**, where the system ended it at stop 31 of 153. It needed 6.
- **At most 52 cells stand loaded at the end of any stop**, of 7,414 met. All of them stood before.
- **The median frame is the same.** A long crossing's update takes about 0.6 ms more.
- **A start reads the mod list's files in about 0.1 s more**, for the table that says which cell a number is placed in.

## Memory

`held` is the anonymous memory at the tour's end, or at its most where a cap stood.

| content, cap | before | after | loaded cells at the most of any stop's end, before and after |
|---|---|---|---|
| mod list, none | 8.2 GiB | 6.4 GiB | 7,414 and 52 |
| mod list, 4 GiB | ended at stop 31 of 153 | 3.2 GiB | 52 |
| vanilla, none | 1.8 GiB | 1.6 GiB | 2,205 and 52 |

Under 4 GiB the process held 3.0 GiB at the tour's eighth and 3.2 at its end, so nothing is left that grows with the
way travelled. Without a cap, what still grows is the caches, which have no need to yield.

## Frames

The code before and after, turn about, three times each over the same three land legs and five rooms of the mod list.
Milliseconds, the three runs of each.

| | before | after |
|---|---|---|
| median place's median | 3.04, 3.14, 3.01 | 3.01, 3.03, 2.96 |
| median place's p99 | 4.57, 4.59, 4.30 | 4.14, 4.40, 4.93 |
| the busiest land leg's median | 4.02, 3.99, 3.98 | 4.07, 4.24, 4.10 |
| of it, the walk of the scene | 0.90, 0.88, 0.89 | 0.93, 0.96, 0.93 |
| the densest city's update, p99 | 15.7, 15.6, 15.3 | 16.1, 16.2, 16.3 |
| worst frame | 196, 215, 213 | 202, 211, 235 |

- **Place by place nothing moves**: the median of the ratios is 0.998 for the median frame and 1.004 for the p99.
- **The walk's 0.04 ms is in code that did not change.** That the heap lies differently is a guess.
- The worst frame is a crossing into a dense city, as before, and its runs overlap.

## Saves of long games

Each cell of a loaded save let go and read back twice, in a debug build, and held against what it was: what a save would
write of it, byte for byte, and every object with its place, count and state. None differed.

| save | cells | objects | kept of them | let go, median and worst | read back, median and worst |
|---|---|---|---|---|---|
| mod list, 9.6 MB | 2,146 | 553,062 | 8.5 MiB | 0.02, 1.2 ms | 0.03, 2.7 ms |
| vanilla, 1.6 MB | 302 | 45,899 | 1.2 MiB | 0.02, 0.5 ms | 0.03, 1.0 ms |
| vanilla, 1.8 MB | 452 | 37,477 | 1.4 MiB | 0.02, 0.4 ms | 0.03, 1.1 ms |
| vanilla, 1.1 MB | 221 | 36,777 | 0.8 MiB | 0.02, 0.2 ms | 0.04, 1.1 ms |

## The start

`omw micro content` over the mod list's twelve content files: `read` from 1,154 to 1,256 ms, each spread 6 to 7%, and
`cells`, every cell loaded as play does, from 357 to 350.

Not measured: ESM4 content, whose cells are not let go, and the handheld.
