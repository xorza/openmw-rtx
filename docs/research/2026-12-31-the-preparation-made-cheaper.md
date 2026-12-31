# The preparation of the navigation mesh, made cheaper

Each step of the work on what a tile costs, against the build before it. Vanilla, the release build, an empty tile
store. `nav --build` prepares the world and records it; the one-thread runs do one place in eight or in 32, picked by
its key, the same each time. The laptop is a high-end one on which the harness gives the preparation 15 threads, the
handheld a gaming handheld with 7.

## The baseline

At `c47376a17b`:

| | places | threads | wall | CPU |
|---|---|---|---|---|
| laptop | all 3,130 | 15 | 122.5 s | 1,828 s |
| laptop | one in 8 | 1 | 117.0 s | 117 s |
| handheld | one in 8 | 7 | 58.1 s | 401 s |
| handheld | one in 32 | 1 | 49.5 s | 49 s |

| laptop, all threads | mean | p99 | longest |
|---|---|---|---|
| a room | 217 ms | 2,294 ms | 4,060 ms |
| an outdoor cell | 858 ms | 1,266 ms | 1,840 ms |

229,290 meshes of 226 MiB: 176,319 of ground and water, 31,898 of ground alone, 10,367 of water alone and 10,706 of
nothing. The laptop and the handheld built the same bytes.

One tile in 400 of the world, on the laptop, by `omw micro nav`:

| stage | one thread | 16 threads |
|---|---|---|
| voxels, a ground | 757 µs | 1,427 µs |
| polygons, a mesh | 3.28 ms | 6.26 ms |
| Detour's bytes, a mesh | 1.6 µs | 2.6 µs |
| the key, a ground | 1.0 µs | 1.6 µs |

A path between two joined pathgrid nodes takes a person 2.2 µs by the mean, 8.5 µs at the p99 and 164 µs at the
longest. Between the two nodes of a cell that lie farthest apart it is 9.3, 55 and 102 µs.

## One box for every tile, and no water under land

The two together, against the baseline:

| | places | threads | wall | |
|---|---|---|---|---|
| laptop | all | 15 | 122.5 → 90.2 s | -26% |
| laptop | one in 8 | 1 | 117.0 → 87.1 s | -26% |
| handheld | one in 8 | 7 | 58.1 → 41.9 s | -28% |

200,290 meshes are left of 229,290, and 215 MiB of 226. An outdoor cell takes 592 ms in place of 858, a room the same
as before, as it has neither land nor sea.

`nav --against` found no pathgrid edge changed: 195,043 of them in 1,386 places, over three sizes of walker, the ways
found, missed and led round being the same lines in both files.
