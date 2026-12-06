# Work a batch does once, measured — 2026-12-06

Six items of the fork's review named work a batch does once where the code does it once an item, each an estimate
and each to be measured before it was touched. At `6b5d215c7b`, the release flavour on the desk, a high-end NVIDIA
laptop GPU, vanilla Morrowind: `./omw release profile --suite=far` (a reach of thirty cells, 2,400 measured frames,
27.8 s of every thread's time) and `--suite=streaming` (the crossing, 597 frames, 2.35 s), and timers added for a
run and removed after it.

## A visibility gate told to every held cell

`CellPlacer::setGate`, timed a call over `./omw release bench --suite=far`: the 183 gates of a load change on one
frame, before the world is held, over 23 held cells, **8.0 µs for all of them, 44 ns a gate, 1.9 ns a held cell a
gate**. At that rate one gate over the 3,721 cells a reach of thirty holds is 7 µs, and a story's step changes a
few. A thousand gates over a held world would be 7 ms and is no frame the game has: every gate changes at a load.

## The size rule's search, every held cell on every frame

`CellPlacer::place` is the first of the program's own functions in the far profile, 3.97% of the samples in
itself, 0.47 ms a frame, on frames where nothing moves. By line: the radius read through a placement's reference
in the search 1.29%, a row's index 0.78%, the ground's flattening 0.69%, the cell's distance 0.43%.

With the two radii the last answer stood between kept on the cell (`HeldCell::mShownAt`), so the search runs only
when the threshold leaves them:

| | before | after |
|---|---:|---:|
| `CellPlacer::place`, its own samples | 3.97% | 2.29% |
| `place` at Seyda Neen, median and p99 | 0.68, 0.83 ms | 0.59, 0.88 ms |
| `place` at Vivec, median and p99 | 1.03, 1.19 ms | 0.98, 1.10 ms |

The frame is the card's at both places, 5.6 and 5.9 ms, and does not move. The billboards' turn, which the same
item named, is in neither profile.

## The light grid made again when a lamp comes or goes

`LightGrid::rebuild`, timed a call:

| | calls that built | a build, mean and worst | a call that did not, mean |
|---|---:|---:|---:|
| the crossing | 376 of 1,171 | 0.17, 0.66 ms | 2.2 µs |
| the seven exteriors | 634 of 11,241 | 0.17, 0.70 ms | 1.7 µs |
| the lamps' rooms | 4 of 4,004 | 6.5, 13 µs | 0.2 µs |

The worst build wrote a list of 326,832 entries, 1.3 MiB, for 324 lamps. A torch lit in a room is 13 µs. The
builds of a crossing fall on the frames a cell arrives, whose worst is the game's own update, 15 to 20 ms.

## What neither profile holds

`MeshReader::gatherBeside` and the walk under it, the split normals' unpacking and packing
(`Shaders::unpackNormal`, `PackedStreams::append`) and `AsyncNavMeshUpdater::post` have no sample in either
profile's 328 and more rows; the shape pass whole is 0.60% of the crossing, its digest most of it.
