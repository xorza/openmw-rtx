# A word for two noise streams — 2026-12-29

The release harness visited the ship, the ship at dawn and the guild, in that order.
A triple follows those views in milliseconds. Each run divides measured frames by total
wall time. Tables give the median of those rates, medians of the frame and GPU percentiles,
and the largest frame seen in each view across runs. A range spans the changes in the
three views. [Control runs and resolutions](2026-12-29-stage-traffic.md#repeated-controls)
apply throughout.

## The shape of the table

The tone pass reached 82% of peak on the desk's L1 pipeline. Neighbouring lanes dither
with the same channel at a stride of 56 bytes. The samples of a disc or hemisphere read two
consecutive channels each, with the same stride. The first trials held the landing list at
the branch start and changed the stride. The desk took 1,050 frames after a four-second
warm-up. The integrated run excluded one of the two plane trials by the control above.

| Host and layout | Average FPS | Direct | Bounce | Air | Tone |
|---|---:|---:|---:|---:|---:|
| Desk · floats in planes | 195.15 → 196.43 | −3.1% to −2.4% | −1.6% to −1.0% | −1.0% to −0.4% | −6.7% to −4.7% |
| Desk · floats in pairs | 195.15 → 196.94 | −4.3% to −3.7% | −1.8% to −1.1% | −1.4% to −1.0% | −6.7% to −5.8% |
| Desk · packed ranks | 195.15 → 196.96 | −4.1% to −3.5% | −1.3% to −0.9% | −1.0% to −0.7% | −6.7% to −4.7% |
| Handheld · floats in planes | 13.43 → 13.48 | −1.0% to +0.1% | −1.2% to −0.5% | −1.2% to −1.0% | −8.0% to −7.5% |
| Handheld · floats in pairs | 13.43 → 13.48 | −0.8% to −0.3% | −1.1% to −0.5% | −1.1% to −1.0% | −7.6% to −7.2% |
| Handheld · packed ranks | 13.43 → 13.50 | −1.2% to −0.6% | −1.6% to −0.8% | −1.4% to −1.2% | −6.8% to −6.3% |
| Integrated · floats in planes | 20.58 → 20.66 | −1.0% to −0.5% | −0.7% to −0.2% | −1.8% to −1.1% | −5.0% to −4.4% |
| Integrated · floats in pairs | 20.58 → 20.66 | −1.0% to −0.5% | −0.7% to −0.3% | −1.7% to −0.9% | −4.8% to −3.5% |
| Integrated · packed ranks | 20.58 → 20.65 | −0.9% to −0.5% | −0.6% to −0.2% | −1.8% to −1.0% | −4.8% to −2.0% |

The table covers 4,096 pixels and 14 streams. The old midpoint was (r + ½) / 4,096.
Its odd numerator 2r + 1 fits in 13 bits and multiplying by 1 / 8,192 is exact.
Two such numerators fit in four bytes. Each of the tables used for lighting and HDR
now holds 112 KiB in place of 224 KiB.

## A single load

The packed table alone still computed two addresses for the same word in one draw.
The optimised modules made seven table addresses in direct light, two each in the
bounce and the depth of the fog, and three in the scatter. Reading a word explicitly
for each direction reduced these to four, one, one and two. These are static counts.
The driver can merge reads and a ray need not visit every site. The integrated
control excluded one baseline and one disc-only run, and with four rays two
baselines and one paired run. All the combined runs in the last table met the
control.

| Host and layout | Average FPS | Direct | Bounce | Air | Tone |
|---|---:|---:|---:|---:|---:|
| Desk · two lookups | 196.74 → 197.96 | −3.6% to −3.2% | −1.8% to −0.6% | −1.1% to −0.1% | −5.7% to −4.2% |
| Desk · disc only | 196.74 → 199.70 | −5.6% to −4.3% | −2.4% to −1.0% | −2.7% to −1.1% | −6.8% to −4.2% |
| Desk · all pairs | 196.74 → 198.54 | −5.0% to −4.2% | −1.5% to −1.2% | −1.4% | −5.7% to −4.2% |
| Handheld · two lookups | 13.43 → 13.50 | −1.1% to −0.6% | −1.3% to −0.9% | −1.5% to −1.3% | −6.7% to −6.2% |
| Handheld · disc only | 13.43 → 13.50 | −1.2% to −0.6% | −1.5% to −0.7% | −1.5% to −1.1% | −6.7% to −6.3% |
| Handheld · all pairs | 13.43 → 13.50 | −1.2% to −0.6% | −1.5% to −0.9% | −1.4% to −0.8% | −6.7% to −6.3% |
| Integrated · two lookups | 20.57 → 20.62 | −0.8% to −0.5% | −0.6% to −0.2% | −1.8% to −0.9% | −4.9% to −1.7% |
| Integrated · disc only | 20.57 → 20.46 | +2.3% to +5.6% | −0.8% to −0.2% | −2.1% to −1.0% | −4.9% to −2.1% |
| Integrated · all pairs | 20.57 → 20.63 | −1.0% to −0.5% | −0.6% to −0.2% | −2.0% to −0.9% | −4.8% to −1.7% |

With four indirect rays, against the original layout and landing list.

| Host and layout | Average FPS | Direct | Bounce | Air | Tone |
|---|---:|---:|---:|---:|---:|
| Desk · two lookups | 127.31 → 127.93 | −4.0% to −3.5% | −1.6% to −1.3% | −1.1% to −0.8% | −6.6% to −5.4% |
| Desk · all pairs | 127.31 → 128.48 | −4.4% to −4.2% | −1.5% to −1.3% | −1.4% to −1.1% | −6.3% to −4.2% |
| Handheld · two lookups | 6.87 → 6.90 | −1.0% to −0.5% | −0.9% to −0.8% | −1.5% to −1.4% | −6.5% to −6.4% |
| Handheld · all pairs | 6.87 → 6.90 | −1.1% to −0.5% | −1.0% to −0.9% | −1.3% to −0.9% | −6.6% to −6.4% |
| Integrated · two lookups | 10.59 → 10.63 | −0.5% to −0.2% | −0.8% to −0.2% | −2.1% to −1.1% | −5.0% to −1.8% |
| Integrated · all pairs | 10.59 → 10.62 | −0.6% to −0.4% | −0.7% to −0.2% | −2.0% to −1.0% | −5.1% to −1.8% |

## With the landing list

Tested the final shader source with the draw type in the list on both sides. The
two ways of reading the packed word below use the same data and number of bytes.

| Host and layout | Average FPS | Direct | Bounce | Air | Tone |
|---|---:|---:|---:|---:|---:|
| Desk · two lookups | 197.73 → 199.25 | −4.1% to −2.9% | −1.7% to −0.5% | −1.2% to −0.5% | −5.7% to −4.2% |
| Desk · one lookup | 197.73 → 200.19 | −4.7% to −3.9% | −1.2% to −0.5% | −0.9% to −0.7% | −5.7% to −4.2% |
| Handheld · two lookups | 13.62 → 13.65 | −0.8% to −<0.1% | −0.8% to −0.1% | −1.5% to −0.9% | −6.7% to −6.3% |
| Handheld · one lookup | 13.62 → 13.65 | −0.7% to −<0.1% | −0.7% to −0.2% | −1.3% to −0.8% | −6.7% to −6.2% |
| Integrated · two lookups | 20.74 → 20.80 | −0.8% to −0.5% | −0.6% to −0.4% | −1.9% to −0.7% | −4.8% to −1.8% |
| Integrated · one lookup | 20.74 → 20.81 | −0.8% to −0.5% | −0.6% to −0.4% | −1.9% to −0.7% | −4.8% to −1.8% |

| Host | FPS | Change | Direct | Bounce | Air | Tone |
|---|---:|---:|---:|---:|---:|---:|
| Desk | 197.73 → 200.19 | +1.24% | 0.558 / 0.780 / 0.564 → 0.536 / 0.743 / 0.542 | 0.356 / 0.356 / 0.349 → 0.352 / 0.352 / 0.347 | 0.247 / 0.315 / 0.148 → 0.244 / 0.312 / 0.147 | 0.045 / 0.046 / 0.047 → 0.043 / 0.043 / 0.045 |
| Handheld | 13.62 → 13.65 | +0.26% | 11.077 / 20.145 / 8.727 → 10.996 / 19.995 / 8.725 | 13.242 / 12.958 / 8.002 → 13.200 / 12.935 / 7.943 | 5.654 / 8.431 / 1.490 → 5.582 / 8.365 / 1.477 | 0.322 / 0.317 / 0.317 → 0.302 / 0.297 / 0.295 |
| Integrated | 20.74 → 20.81 | +0.35% | 6.322 / 10.645 / 9.248 → 6.290 / 10.588 / 9.178 | 6.905 / 6.895 / 7.267 → 6.863 / 6.852 / 7.239 | 3.224 / 4.974 / 1.622 → 3.163 / 4.886 / 1.611 | 0.289 / 0.289 / 0.350 → 0.276 / 0.275 / 0.344 |

| Host | Frame median | Frame p99 | Worst frame |
|---|---:|---:|---:|
| Desk | 4.856 / 5.230 / 4.668 → 4.810 / 5.031 / 4.672 | 10.607 / 11.288 / 10.444 → 10.760 / 10.791 / 10.076 | 13.174 / 16.628 / 13.721 → 13.977 / 14.153 / 12.723 |
| Handheld | 78.031 / 89.539 / 51.922 → 77.894 / 89.256 / 51.841 | 83.667 / 97.736 / 55.780 → 83.213 / 97.918 / 55.495 | 87.420 / 104.204 / 60.222 → 88.639 / 104.806 / 57.866 |
| Integrated | 44.089 / 50.596 / 50.474 → 43.943 / 50.359 / 50.327 | 47.134 / 53.382 / 52.095 → 47.047 / 52.995 / 52.020 | 47.656 / 57.648 / 52.494 → 48.222 / 54.448 / 53.320 |

The host compared every channel with all 4,096 midpoint values and the pinned
pixel ranks. The old and new shaders agreed on 108 raw and 120 reconstructed
frames on the desk. The four raw runs covered three blue-noise rays, four hash-based
rays, and two rays with each of the replacement materials and the Repack.
The reconstructed runs used FSR and DLSS. The incremental test build peaked
at 10.7 GiB. Five host tests and 39 device tests passed.
