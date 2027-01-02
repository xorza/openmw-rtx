# Cold navigation builds

With [compact tiles](#compact-tiles) the median preparation time on an empty store was 13.99 s for
vanilla and 77.85 s for Fullrest. Each of the three passes below compares against its own baseline.
The [second pass](#second-pass) kept the original tile format. The third changed it and compared
meshes after expanding them to the old layout.

In the first pass, preparing navigation took 11.2 s less for vanilla, 12.2 s less for the PBR profile
and 44.5 s less for Fullrest. The longest room in Fullrest fell from 131.8 to 34.5 s. All three profiles
produced the same tile bytes as their baselines.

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

## Compact tiles

Preparing navigation took 10.1% less time on vanilla and 11.6% less on Fullrest at 31 workers.
Reusing the solid span pool and the open field helped most in the full build. Version 10 stores
each polygon's extra detail vertices and two counts. The index keeps its file layout. Existing
version 9 caches need one rebuild.

The baseline for this pass is `f8a156e0c7`. The timings cover the same preparation interval as
in the first pass.

### Precision and storage

Rounding the geometry to binary16 changed 330 of 374 vanilla voxel fields and 379 of 403 Fullrest
fields. The final mesh differed on 287 of 468 and 390 of 661 builds. Rounding just the stored detail
coordinates changed every nonempty sample mesh. Of the 88,959 input vertices in Akulakhan's
Chamber, 539 had a component that would overflow binary16. All of them were finite in binary32.

Even reconstructing corners in binary32 from the integer vertices lost the rounding
from cropping the border on 1,274 vanilla and 8,933 Fullrest tiles. One horizontal offset per
tile restored it on both axes.

Storage in decimal MB, counting each tile once in every place where it is stored. Mesh blocks have
the same size in memory and on disk before compression. A place adds a count, keys and sizes. The
compressed figures are the payload bytes reported by `nav --build`, excluding the content store's
trailers, filesystem allocation and the separate index. The runs visited 3,130 and 11,431 places.
Only places with tiles produce a file.

| Profile | Place files | Stored tiles | Mesh blocks | Place payloads | LZ4 payloads |
|---|---:|---:|---:|---:|---:|
| Vanilla | 3,111 | 201,755 | 359.70 → 211.89 | 364.57 → 216.76 | 220.59 → 151.19 |
| Fullrest | 11,387 | 827,933 | 1,819.07 → 1,009.01 | 1,839.03 → 1,028.97 | 1,057.17 → 681.26 |

The mesh buffers shrank 41.1% and 44.5%. The compressed payloads shrank 31.5% and 35.6%.
A 160 × 160 land field also saved 51,200 bytes during construction. The sorted tile keys, place
numbers and prefix table used 4.32 MB in vanilla and 17.71 MB in Fullrest, including place keys.
The previous arrays needed 4.86 and 19.96 MB at the same capacities for keys and places.

The next table counts every place once. Retained bytes are the sum of the cache charges for all
the packs, including keys, object storage and alignment gaps. At runtime the budget limits which
packs stay resident. The allocation columns count C++ allocations and cumulative requested bytes
during decompression and parsing, starting with the compressed payload in memory.

| Profile | Retained, MB | Less retained | Allocations | Allocated, MB |
|---|---:|---:|---:|---:|
| Vanilla | 367.85 → 219.09 | 40.4% | 214,199 → 9,333 | 957.77 → 435.71 |
| Fullrest | 1,852.46 → 1,038.50 | 43.9% | 873,481 → 34,161 | 4,768.26 → 2,066.93 |

The previous reader used four allocations per place and one per tile. The new reader uses three
per place. The decompressed payload is temporary. The cache retains the key table and one aligned
buffer for all of the place's meshes.

In the release store benchmark each of 64 places held 90 tiles. With the files in the system cache,
reading a place took 16.78 → 8.18 µs at the median. An in-memory tile hit took 100.86 → 72.70 ns.
These are ten runs per binary, five each way on a single performance core. The preparation timer
excludes reading the meshes back.

### Builds with an empty store

Each pair ran the previous and new release binaries with a fresh store on the same drive. The
order reversed each pair. The table gives medians by version. For each kind of place the median and
p99 are medians of the runs' values. The longest time is the maximum over all runs.

| Profile | Workers | Pairs | Wall, s | Less time | CPU, s |
|---|---:|---:|---:|---:|---:|
| Vanilla | 31 | 4 | 15.57 → 13.99 | 10.1% | 447 → 420 |
| Fullrest | 31 | 2 | 88.02 → 77.85 | 11.6% | 2,499 → 2,320 |
| Vanilla | 15 | 2 | 23.77 → 21.84 | 8.1% | 352 → 325 |

| Profile | Workers | Place | Median, ms | p99, ms | Longest, ms |
|---|---:|---|---:|---:|---:|
| Vanilla | 31 | Room | 21.7 → 20.0 | 881.2 → 755.6 | 1,537.0 → 1,272.6 |
| Vanilla | 31 | Outdoor cell | 230.9 → 212.1 | 517.8 → 421.7 | 678.2 → 618.2 |
| Fullrest | 31 | Room | 22.5 → 20.5 | 1,728.8 → 1,510.8 | 15,815.5 → 11,764.8 |
| Fullrest | 31 | Outdoor cell | 329.4 → 296.9 | 1,026.9 → 854.8 | 1,950.6 → 1,764.4 |
| Vanilla | 15 | Room | 16.1 → 15.0 | 674.0 → 621.8 | 1,169.7 → 991.3 |
| Vanilla | 15 | Outdoor cell | 171.1 → 157.0 | 369.6 → 333.8 | 535.3 → 480.5 |

Reusing the span pool and open field for the tiles of one place reduced demand for new pages.
A sample of 28,667 minor faults before reuse attributed 45% to the span pool and 43% to opening
the ground. Each worker releases its buffers after the place. The peak resident size and fault counts
cover the entire harness process, including reading the meshes back. The first peak column gives
the median of the runs, the second the highest peak.

| Profile | Workers | Peak RSS, MiB | Highest peak, MiB | Minor faults, millions |
|---|---:|---:|---:|---:|
| Vanilla | 31 | 1,373.1 → 1,400.8 | 1,375.6 → 1,401.3 | 9.49 → 1.39 |
| Fullrest | 31 | 3,641.1 → 3,631.3 | 3,665.6 → 3,646.2 | 59.37 → 7.33 |
| Vanilla | 15 | 1,264.7 → 1,277.6 | 1,270.1 → 1,280.5 | 12.99 → 1.49 |

### Tile replay and CPU counters

Each worker built the full sample. The medians use eight timed passes on one performance core and
six on sixteen threads. The binaries ran in both orders. The benchmark kept one builder per worker
across the sample. In a world build a builder serves the tiles of one place.

| Sample | Workers | Voxels, ms | Less time | Polygons, ms | Less time |
|---|---:|---:|---:|---:|---:|
| Vanilla | 1 | 167.06 → 162.07 | 3.0% | 231.57 → 221.96 | 4.2% |
| Fullrest | 1 | 343.96 → 334.97 | 2.6% | 419.73 → 406.97 | 3.0% |
| Deep Waters | 1 | 65.67 → 42.06 | 36.0% | 290.02 → 260.69 | 10.1% |
| Vanilla | 16 | 278.03 → 269.54 | 3.1% | 438.19 → 422.50 | 3.6% |
| Fullrest | 16 | 577.72 → 553.53 | 4.2% | 791.58 → 768.30 | 2.9% |
| Deep Waters | 16 | 206.39 → 103.75 | 49.7% | 721.13 → 671.52 | 6.9% |

The user-space counters include setup and four passes through each of the two stages. The table gives
the medians of four runs per release binary on one performance core.

| Counter | Vanilla | Change | Fullrest | Change |
|---|---:|---:|---:|---:|
| Cycles, billions | 12.26 → 11.82 | −3.6% | 23.16 → 22.38 | −3.4% |
| Instructions, billions | 39.75 → 38.17 | −4.0% | 66.39 → 63.78 | −3.9% |
| Branches, billions | 6.11 → 5.67 | −7.2% | 10.57 → 9.78 | −7.4% |
| Branch misses, millions | 73.42 → 73.53 | +0.1% | 201.52 → 202.41 | +0.4% |
| L1 data load misses, millions | 29.84 → 26.17 | −12.3% | 75.34 → 69.94 | −7.2% |
| Cache misses, millions | 4.87 → 4.77 | −2.1% | 8.59 → 8.53 | −0.8% |

In a sampled vanilla build with a memory-backed store and 31 workers, rasterizing triangles took
33.73% of the CPU samples, opening ground 25.26%, height detail 11.62% and cutting regions 7.75%.
The time in rasterization includes inserting the solid spans. The profile covered 13.27 s of
preparation and 398.69 CPU seconds.

### Checking the geometry

Keeping the ground key stable preserved the sample. The tile keys and the stored bytes changed,
so both the microbenchmark and the whole preparation reported different output digests. Expanding
each compact block to the old layout reproduced every byte of all 1,029,688 stored meshes in their
original order within each place, including repetitions. The unique mesh counts remained
200,290 and 824,132. The same two Fullrest tiles exceeded the supported height range in both builds.

A separate check at three world offsets compared the graphs built from the vanilla, Fullrest
and Deep Waters samples. It matched polygon corners, triangle data, accepted links and 1,145,970
nearest-point probes. The previous and new builders also ran side by side under AddressSanitizer
and UndefinedBehaviorSanitizer on 100,000 shallow and grid-edge triangles, a million rows of spans,
50,000 fields with unordered spans and water, 25,000 rasterizations and 25,000 comparisons through
open floors, contours, polygons and detail.

The version 10 digests were `49cfce73087d7024a88195b1d3676ea0` for vanilla and
`1fdfc7c91347be8040fca07cd5111764` for Fullrest. Every timed run matched its version's digest.

The pathgrid reports matched byte for byte across 195,043 vanilla and 843,155 Fullrest edge
queries at three walker sizes. Both Fullrest builds returned failure. In the same 1,330 cases
a larger walker could find a route between endpoints where a smaller walker could not.

The walker reports also matched byte for byte, including travel times. In vanilla 53 of 60 legs
ended in arrival, and in Fullrest 65 of 72. Each profile had seven legs with no route.

The pathgrid check also exercises sizes that the creatures present at startup do not need.
The first Fullrest traversal added about 270,000 individual tiles to the version 10 cache.
From the first cell load to the last, the log spanned 398.13 s on that visit and 190.64 s on
the repeat. The version 9 cache already held individual tiles and the same traversal took
213.53 s. Each observation covered 8,199 loads and excluded startup preparation. The repeat
produced the same pathgrid report.
