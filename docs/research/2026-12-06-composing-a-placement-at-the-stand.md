# Composing a placement's transform at the stand — 2026-12-06

What it would cost the frame a cell enters the reach on to compose each placement's world transform where the
placement is stood (`CellPlacer::stand`), in place of where its cell is adopted, which would take a held
placement from 96 bytes to 32. Asked by the decision "A placement keeps its transform" of the renderer's review,
which keeps it stored. At `eee0accfb0` with the ring's reference rows on top, release build, on the desk, a
high-end NVIDIA laptop GPU and 64 GB; counters added to `CellPlacer` for the runs and removed after them.

## What was counted

Two sampled tours (`./omw release tour --every=4`), vanilla Morrowind and the Fullrest Repack. A walk is one
`CellPlacer::place` over every cell held.

| | vanilla | the Repack |
|---|---:|---:|
| walks | 17,539 | 50,682 |
| walks that stood any placement | 7,118 | 22,747 |
| placements stood, all walks | 514,025 | 1,656,196 |
| placements stood on a walk that stood any, mean | 72 | 73 |
| placements stood on one walk, the most | 5,340 | 13,422 |
| `standingOf`, a call, over every placement adopted | 18 ns | 19 ns |
| adopting a placement, whole (`adoptPlacements`' loop) | 66 ns | 75 ns |
| placements adopted | 1,018,667 | 4,165,559 |

`standingOf` was timed in a loop of its own over each adopted cell's placements, after the adoption, so the figure
is the composition alone: a product of two 4×4 matrices in doubles and a narrowing, for a part under no
billboard, which is nearly every part (the Repack's first land leg held 624 turned placements at the most).

## What composing at the stand would cost

- The worst walk: 13,422 × 19 ns = 0.26 ms on the Repack, 5,340 × 18 ns = 0.10 ms on vanilla, on the frame a row
  of cells enters the reach, which is already a crossing's.
- A walk that stands anything, at the mean: 73 × 19 ns = 1.4 µs.
- Adoption would lose the same 19 of its 75 ns a placement, off the frame's worst by nothing: one cell is adopted
  a frame.
- A placement stood again after it left the reach would be composed again, where today it is composed once a
  cell's holding.

The handheld was not measured: its processor is the slower, so its worst walk would cost more than the desk's
0.26 ms, and by how much is not known here.

## What it would give back

64 bytes a held placement. The Repack's first land leg held 336,096 placements on one sampled walk of a debug run,
20.5 MiB of transforms; what the rows' kept room holds beyond that was not measured here.

## Read against the decision

A quarter of a millisecond on the desk's worst crossing frame, more on the handheld's, against some twenty
mebibytes of live rows. The decision to keep the transform stored was made on the rule that a frame reads what it
was handed; these figures are what it can be reopened on.
