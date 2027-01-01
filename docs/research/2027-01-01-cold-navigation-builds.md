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

## Second pass

Preparing navigation took 20–23% less time than after the first pass. The longest room in Fullrest
fell from 33.64 to 15.47 s. All three profiles kept the same mesh bytes.

The baseline here is `4da8757e94`, the result of the first pass. Each pair below starts in a new empty
store on the same drive. The preparation timer and content profiles are the same as above. The game
uses all but one available CPU for navigation. Passing `--cpus=all` lets the harness use all available
cores. Without that option the harness kept to the performance cores.

### Whole builds on disk

Each line is one pair, baseline first. The place timings are from the same builds. The wall clock covers
navigation preparation alone.

| Profile | Workers | Wall, s | Less time | CPU, s |
|---|---:|---:|---:|---:|
| Vanilla | 31 | 18.92 → 15.10 | 20.2% | 555 → 436 |
| PBR | 31 | 20.10 → 15.55 | 22.6% | 582 → 449 |
| Fullrest | 31 | 110.96 → 87.43 | 21.2% | 3,219 → 2,494 |
| Vanilla | 15 | 30.52 → 23.49 | 23.0% | 453 → 348 |

| Profile | Workers | Place | Median, ms | p99, ms | Longest, ms |
|---|---:|---|---:|---:|---:|
| Vanilla | 31 | Room | 27 → 21 | 1,160 → 868 | 2,196 → 1,420 |
| Vanilla | 31 | Outdoor cell | 280 → 227 | 634 → 504 | 869 → 669 |
| PBR | 31 | Room | 29 → 21 | 1,253 → 910 | 2,317 → 1,456 |
| PBR | 31 | Outdoor cell | 292 → 231 | 655 → 501 | 912 → 682 |
| Fullrest | 31 | Room | 31 → 23 | 2,256 → 1,714 | 33,643 → 15,471 |
| Fullrest | 31 | Outdoor cell | 408 → 325 | 1,241 → 1,016 | 2,282 → 1,878 |
| Vanilla | 15 | Room | 21 → 16 | 881 → 652 | 1,816 → 1,145 |
| Vanilla | 15 | Outdoor cell | 217 → 169 | 487 → 368 | 701 → 542 |

### Tile samples

For single-thread timings, each binary ran three passes on the same performance core. Then the binaries
ran in reverse order for another three passes each. At 16 threads each thread built the entire sample,
with three timed passes. The figures are medians in ms. Deep Waters covers 15 grounds and 45 meshes.

| Sample | Threads | Voxels | Less time | Polygons | Less time |
|---|---:|---:|---:|---:|---:|
| Vanilla | 1 | 183.65 → 166.65 | 9.3% | 312.08 → 230.79 | 26.0% |
| Vanilla | 16 | 312.06 → 270.70 | 13.3% | 592.15 → 428.53 | 27.6% |
| Fullrest | 1 | 376.32 → 344.50 | 8.5% | 539.57 → 420.01 | 22.2% |
| Fullrest | 16 | 630.22 → 562.71 | 10.7% | 1,021.95 → 770.03 | 24.7% |
| Deep Waters | 1 | 228.43 → 65.08 | 71.5% | 833.19 → 284.50 | 65.9% |

Gathering the 81 tiles of the town benchmark fell from 10.21 to 2.70 ms over twelve alternating runs.
The release `micro nav` comparison on vanilla took 501.24 → 450.25 µs per ground and 685.91 → 511.51 µs
per mesh over seven runs, with matching input and output digests.

### CPU work

The counters below are medians of four runs per binary on the vanilla sample. Each run measured four
passes of each stage with `perf stat`, including setup, on the performance cores. The first baseline run
had 37.53 million L1 data load misses. The other three had 30.74 to 30.97 million.

| Counter | Before | After | Change |
|---|---:|---:|---:|
| Cycles | 15.40 billion | 12.26 billion | −20.3% |
| Instructions | 55.68 billion | 39.80 billion | −28.5% |
| Branches | 8.19 billion | 6.12 billion | −25.3% |
| Branch misses | 81.90 million | 73.42 million | −10.4% |
| L1 data load misses | 30.89 million | 29.74 million | −3.7% |
| Cache misses | 4,829,546 | 4,830,362 | +0.02% |

In a separate whole vanilla build with a memory-backed store and CPU sampling, rasterizing triangles
accounted for 32.6% of CPU samples, opening ground 25.8%, height detail 11.0% and regions 7.1%. Testing
polygon pairs for a merge fell from 2.57% to 0.61% after adding the edge filter and SIMD corner comparisons.
The last profiled run took 14.61 s.

### Equivalence

Each full build matched the [mesh counts and digests above](#output). The two Fullrest tiles outside
the supported height range failed in both runs. The counts of missing triangle corners and multiple
region outlines also matched on each profile. The 195,043 vanilla pathgrid edges covered three walker
sizes. Each size had byte-identical lists of unreachable edges and detours before and after the change.

The previous and new builders ran side by side with AddressSanitizer and UndefinedBehaviorSanitizer.
They agreed on 12,500 geometry inputs, 25,000 fields of unordered spans and water overlays, 12,500
rasterized fields and 50,000 shallow or grid-edge triangles. Another 12,500 fields compared the open
ground, regions, outlines and meshes. Extending the vertex list one sample at a time reproduced all
126,992 triangulations. A separate comparison of 2.4 million polygon pairs selected the same shared
edge as the scalar loops, including pairs with repeated vertices.
