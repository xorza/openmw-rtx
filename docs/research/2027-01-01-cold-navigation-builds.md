# Cold navigation builds

With an empty store on disk, preparing navigation took 11.2 s less for vanilla, 12.2 s less for the PBR
profile and 44.5 s less for Fullrest. The longest room in Fullrest fell from 131.8 to 34.5 s. All three
profiles produced the same tile bytes as their baselines.

The baseline was `afed462d8a` on a high-end laptop. Both release binaries ran `nav --build --cpus=all`
with a new tile store each time. The clock covers the game's `NavMeshPreparation` through its last pending
write. Loading content, looking up the world key, writing the index and reading meshes back for comparison
are outside that interval. The operating system's page cache was left alone.

Vanilla includes both expansions. PBR uses mesh and texture replacers over the same world. Fullrest is the
Morrowind Fullrest Repack with Tamriel Rebuilt.

## An empty store on the game's drive

| Profile | Workers | Wall, s | Less time | CPU, s |
|---|---:|---:|---:|---:|
| Vanilla | 31 | 31.54 → 20.31 | 35.6% | 908 → 596 |
| PBR | 31 | 32.83 → 20.68 | 37.0% | 949 → 608 |
| Fullrest | 31 | 156.49 → 111.98 | 28.4% | 4,534 → 3,273 |

Each worker timed its places separately.

| Profile | Place | Median, ms | p99, ms | Longest, ms |
|---|---|---:|---:|---:|
| Vanilla | Room | 35 → 29 | 1,534 → 1,213 | 2,847 → 2,390 |
| Vanilla | Outdoor cell | 477 → 297 | 905 → 676 | 1,197 → 974 |
| PBR | Room | 36 → 29 | 1,729 → 1,307 | 2,891 → 2,411 |
| PBR | Outdoor cell | 501 → 302 | 917 → 680 | 1,255 → 982 |
| Fullrest | Room | 37 → 31 | 3,009 → 2,252 | 131,804 → 34,495 |
| Fullrest | Outdoor cell | 588 → 413 | 1,480 → 1,243 | 2,903 → 2,371 |

## An empty store in memory

These runs used a memory-backed filesystem for the tile store. Each line is one pair of full builds.
Omitting `--cpus=all` gave the preparation 15 workers.

| Profile | Workers | Wall, s | Less time | CPU, s |
|---|---:|---:|---:|---:|
| Vanilla | 31 | 31.62 → 19.29 | 39.0% | 919 → 550 |
| Vanilla | 31 | 31.25 → 20.22 | 35.3% | 913 → 589 |
| Vanilla | 15 | 49.16 → 30.97 | 37.0% | 729 → 460 |
| PBR | 31 | 33.56 → 20.85 | 37.9% | 954 → 607 |
| Fullrest | 31 | 151.35 → 111.37 | 26.4% | 4,395 → 3,254 |
| Fullrest | 31 | 155.95 → 110.86 | 28.9% | 4,526 → 3,250 |

## Where the CPU time went

For the tile benchmarks, `nav --tiles` selected one ground in 400 of vanilla (374 grounds, 468 meshes) and one
in 1,400 of Fullrest (403 grounds, 661 meshes). Both binaries read the same sample. Times are medians in ms
for one pass over it. With 16 threads each thread builds the whole sample, starting at a different ground.

| Sample | Threads | Runs | Voxels | Polygons |
|---|---:|---:|---:|---:|
| Vanilla | 1 | 5 | 241.20 → 184.26 | 560.47 → 313.46 |
| Vanilla | 16 | 3 | 465.61 → 318.58 | 1,102.65 → 599.83 |
| Fullrest | 1 | 4 | 448.35 → 375.71 | 808.72 → 540.36 |

On the vanilla sample `perf stat` counted the benchmark process with four passes of each stage. The figures are
for the performance cores, including preparation of the sample.

| Counter | Before | After | Change |
|---|---:|---:|---:|
| Cycles | 24.67 billion | 15.44 billion | −37% |
| Instructions | 98.21 billion | 55.68 billion | −43% |
| Branches | 16.51 billion | 8.19 billion | −50% |
| Branch misses | 103.41 million | 81.87 million | −21% |
| L1 data load misses | 71.38 million | 31.01 million | −57% |

The compiler vectorized the slope test over eight columns with packed unsigned minima and maxima. It left
the height samples scalar even in groups of four or eight. Explicit SSE for four samples took that trial from
408 to 383 ms for polygons. Rounding four voxel heights together cost 28 ms on vanilla and 46 ms on
Fullrest, so those stay scalar.

Deep Waters in Fullrest exposed a separate cost. A profile of the room put 44% in opening the ground and 40%
in cutting regions. On 15 of its 152 grounds, marking the columns occupied by the growing layer took the polygon
stage from 4.81 to 2.76 s. Advancing through neighbouring stacks in height order took it to 0.89 s.

## Output

`omw record` compared the digest of the tile keys and mesh bytes read back in key order. Each pair also
matched in stored bytes and polygon counts.

| Profile | Places | Meshes | Stored, MiB | Digest |
|---|---:|---:|---:|---|
| Vanilla | 3,130 | 200,290 | 210.37 | `66b8851ca8dda4a1606696fa9bdd399a` |
| PBR | 3,130 | 201,991 | 211.50 | `259460ccf9fad6401f44e69c154eee7f` |
| Fullrest | 11,431 | 824,132 | 1,008.19 | `a95bc2d879219a8996cc29fc6e1c7f51` |

`nav --against` covered 195,043 vanilla pathgrid edges over three walker sizes. The files listing unreachable
edges and detours were identical. The original and optimized Fullrest builds both reported two failed tile
preparations for ground exceeding the supported height range.

A separate comparison under AddressSanitizer and UndefinedBehaviorSanitizer ran the original and optimized
builders on the same 24,000 random fields. These included overlapping water, triangles extending far beyond the
tile and stacks of floors. The spans, neighbours, regions, contours and meshes matched, including the bits of
the detail vertices and all 1,443,578 detail triangles.
