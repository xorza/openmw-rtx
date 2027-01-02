# Traffic between trace stages — 2026-12-29

## Reading the numbers

The release harness ran the ship, the same ship at dawn and the guild in that order. The three
numbers in a cell follow those views. Each trial's average FPS divides the total measured frames
by their total wall time. The tables use the median of those rates, the median of each view's
frame median and p99, and the largest observed frame. GPU times are medians of the timestamp
intervals. All times are milliseconds. Each run warmed the pipelines before collecting frame times.

A single performance core ran each harness. Builds and tests ran separately from measurements.
The two integrated devices ran at 1280×800 (handheld) and 1280×720 (integrated), the desk at
1920×1080. Unless a row specifies otherwise these are FSR Quality runs with one indirect ray.
The integrated card had two distinct timing ranges, with no clock readings to explain
the difference. During the first shader trials the upscaler stayed the same. Each view
was compared with its own reference, 2.24 / 2.20 / 3.05 ms with vanilla content and
2.24 / 2.20 / 2.13 ms with mapped materials. Keeping runs within 12% of that reference
separates 2.2 ms from 3.2 ms without selecting on the pass under test.

## Repeated controls

Range divided by median, worst spread of the three views. FPS is the suite spread.
The desk's individual peaks move much more than the two passes on the card.

| Host | Runs | FPS | Frame | p99 | Worst | Visibility | Direct | Bounce | Landing | Clamp | Upscale |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Desk | 3 | 0.93% | 1.17% | 4.43% | 13.08% | 3.58% | 3.93% | 0.84% | 0.44% | 2.24% | 2.52% |
| Handheld | 4 | 0.04% | 0.40% | 2.53% | 5.43% | 0.13% | 0.07% | 0.29% | 0.17% | 0.06% | 0.12% |
| Integrated | 5 | 0.14% | 0.57% | 2.25% | 4.73% | 0.87% | 0.55% | 0.24% | 0.38% | 0.36% | 0.19% |

Peak process tree memory in GiB, rounded up to tenths. The desk's first release build used
at least 12.7, the handheld cross-build 16.4, and the integrated release build 18.0.
The two debug test targets together needed 11.2. The integrated timing build peaked at 18.0.

## One word per landing

The starting revision was `27e34521c4`. Each ray previously wrote an entire stage record
to change one bit and its landing loaded that record to read it. The list already contains
one 32-bit word per landing. The top two bits are free at the maximum render height.
They distinguish an ordinary diffuse draw, a sheet, a weighted diffuse draw and a reflection.
The last two need the four-word sample weight. Only a reflection needs a read and write
of the specular channel. The class travels with the originating sample because the landing
can be on an entirely different material.

| Host and content | FPS | Change | Bounce | Landing |
|---|---:|---:|---|---|
| Desk Vanilla | 195.11 → 196.05 | +0.5% | 0.371 / 0.377 / 0.359 → 0.355 / 0.363 / 0.350 | 0.410 / 0.456 / 0.519 → 0.370 / 0.422 / 0.505 |
| Desk PBR | 161.57 → 162.50 | +0.6% | 0.634 / 0.629 / 0.562 → 0.623 / 0.616 / 0.551 | 0.523 / 0.583 / 0.584 → 0.483 / 0.545 / 0.576 |
| Handheld Vanilla | 13.50 → 13.59 | +0.7% | 13.824 / 13.419 / 8.095 → 13.393 / 13.135 / 7.997 | 10.842 / 12.449 / 10.495 → 10.587 / 12.281 / 10.234 |
| Handheld PBR | 11.52 → 11.59 | +0.5% | 17.679 / 18.743 / 11.837 → 17.496 / 18.550 / 11.748 | 13.710 / 16.433 / 11.516 → 13.413 / 16.143 / 11.341 |
| Integrated Vanilla | 20.55 → 20.73 | +0.9% | 7.171 / 7.166 / 7.349 → 6.910 / 6.897 / 7.266 | 6.564 / 7.688 / 8.903 → 6.233 / 7.364 / 8.900 |
| Integrated PBR | 20.43 → 20.94 | +2.5% | 8.719 / 8.720 / 6.111 → 8.457 / 8.458 / 5.902 | 8.506 / 10.191 / 6.471 → 7.494 / 9.039 / 5.751 |

| Host and content | Frame | p99 | Worst |
|---|---|---|---|
| Desk Vanilla | 4.909 / 5.613 / 4.616 → 4.874 / 5.491 / 4.620 | 10.919 / 11.794 / 10.117 → 10.863 / 10.811 / 10.367 | 14.116 / 17.028 / 13.380 → 13.519 / 12.262 / 15.970 |
| Desk PBR | 5.912 / 6.215 / 5.723 → 5.843 / 6.179 / 5.680 | 13.450 / 14.177 / 12.725 → 13.094 / 13.999 / 12.604 | 17.176 / 18.030 / 15.339 → 17.805 / 17.415 / 14.540 |
| Handheld Vanilla | 78.876 / 90.394 / 52.517 → 78.016 / 89.990 / 52.085 | 84.487 / 98.521 / 55.590 → 83.539 / 97.503 / 55.433 | 89.285 / 105.494 / 64.510 → 85.013 / 103.959 / 62.724 |
| Handheld PBR | 89.479 / 106.522 / 63.499 → 88.608 / 106.130 / 63.210 | 97.996 / 115.169 / 69.506 → 98.832 / 114.081 / 69.371 | 98.847 / 121.007 / 73.146 → 99.493 / 114.276 / 70.847 |
| Integrated Vanilla | 44.495 / 51.189 / 50.639 → 44.045 / 50.551 / 50.540 | 47.653 / 54.158 / 52.395 → 46.950 / 54.054 / 52.142 | 48.626 / 54.940 / 52.583 → 47.410 / 54.672 / 53.108 |
| Integrated PBR | 50.468 / 58.138 / 38.585 → 49.192 / 56.559 / 37.730 | 53.661 / 62.842 / 40.728 → 52.872 / 61.843 / 39.844 | 53.874 / 63.758 / 41.132 → 52.890 / 62.270 / 40.241 |

The desk's worst guild frame increased on vanilla. The worst bounce and landing timestamps
of that view stayed below 0.6 ms each. The final comparison repeats this view independently.

## Landing list trials

Each cell is the range of changes in the sum of the bounce and landing medians across
the three views. Negative is faster. The first group uses vanilla, the second PBR.
The last group starts from the frame-wide weight decision. An empty measurement is
shown as a dash.

| Variant | Desk | Handheld | Integrated |
|---|---:|---:|---:|
| Lobe bit only | −3.9% to −0.9% | −1.8% to −0.8% | −2.2% to 0.0% |
| Specialized lobe | −3.1% to +1.3% | −1.9% to −1.0% | −2.2% to −0.7% |
| Specialized lobe and sheet | −4.2% to +14.6% | −2.8% to −1.8% | −3.3% to +1.0% |
| Weight by frame | −8.1% to −2.2% | −2.0% to −1.7% | −4.1% to −1.0% |
| Weight by tile | −8.2% to −2.1% | −2.1% to −1.9% | — |
| Modulation through the queries | −4.3% to −1.2% | −1.2% to −0.9% | — |
| PBR, weight by frame | −2.7% to −1.3% | −0.9% to −0.8% | −5.5% to −3.9% |
| PBR, weight by tile | −2.4% to −1.2% | −0.9% to −0.8% | −6.0% to −4.7% |
| PBR, reflection writes only | −4.2% to −1.5% | −1.4% to −1.0% | −5.5% to −5.2% |
| PBR, weight on mapped tiles | −4.1% to −1.4% | −1.7% to −1.1% | −6.4% to −5.7% |
| PBR, weight on all tiles | −4.1% to −1.7% | −1.7% to −1.0% | −6.0% to −5.5% |
| PBR, two bits and unconditional lobe update | −2.6% to −1.3% | −1.0% to −0.9% | −5.5% to −4.5% |
| PBR, separate flags and unconditional update | −2.8% to −1.3% | −1.1% to −0.8% | −5.6% to −4.6% |
| PBR, two bits and conditional update | −4.2% to −1.6% | −1.8% to −1.0% | −6.4% to −5.5% |
| PBR, separate flags and conditional update | −4.5% to −1.8% | −1.8% to −1.1% | −6.5% to −5.9% |
| PBR, recompute the escaped weight | −4.3% to −1.6% | −1.7% to −1.1% | −6.6% to −5.9% |
| Gather choice from the list | −0.3% to +0.1% | −0.1% to +0.3% | 0.0% to +0.2% |
| Bound the non-gather loop | +0.2% to +0.3% | 0.0% to +0.1% | +0.2% to +5.1% |
| Both gather changes | 0.0% to +0.4% | −0.1% to +0.3% | +0.3% to +5.1% |

On the handheld, the provisional frame-wide decision cut external reads by 9.5%, 9.3%
and 14.3% and issued 18.1%, 18.1% and 19.7% fewer vector stores for the two passes
together. The flag alone saved 4.5%, 4.3% and 6.6% of those reads. These are separate
counter captures at the profiling clock. The store counter counts instructions, not bytes.

The retained form uses one draw kind for both passes. It avoids contradictory flags. A
white diffuse landing recovers exactly the face weight times the frame's share. The same
face function is used for the original sample. A glossy draw still sends its exact weight
and modulation word. The GPU tests cover the coordinate words on a full list and the
one- and four-ray results of a two-sided sheet lit identically on both sides.
