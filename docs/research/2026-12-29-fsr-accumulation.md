# FSR accumulation — 2026-12-29

The release harness visited the ship, the ship at dawn and the guild, in that order.
A triple follows those views in milliseconds. Each run divides measured frames by total
wall time. Tables give the median of those rates, medians of the frame and GPU percentiles,
and the largest frame seen in each view across runs. A range spans the changes in the
three views. [Control runs and resolutions](2026-12-29-stage-traffic.md#repeated-controls)
apply throughout.

The instrumented release put a GPU timestamp between the SDK passes. The last interval
covers accumulation, including the workgroup's Lanczos table. The same dispatches ran
on both sides of each comparison. Runs are controls / trials after warm-up. On the integrated
device, the upscale itself is the subject, so the air pass acts as a separate control.
Its reference was 3.22 / 4.98 / 1.62 ms, within 14% to separate the two timing ranges
without using the time of the pass under test. The slower first view ran at 4.49 ms.

## The nine colour taps

The [full precision upsample](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v1.1.4/sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_upsample.h) passes the coordinates of the nine inputs through
`ClampLoad` before asking for the colour. The callback guarded and clamped them a second
time. The shared callback also handles input preparation. An extra lane at the edge of
that dispatch still needs a zero outside the frame.

The first rows change only the workgroup dimensions and the output bound after the table
barrier. A group of 128 lanes computes all 128 weights in one turn. In a 256-lane group
half the lanes wait for the others. The 8×8 control visits the table twice.

| Host and trial | Runs | FPS | Change | Accumulation |
|---|---:|---:|---:|---:|
| Desk · 16×8 | 11 / 2 | 194.89 → 195.29 | +0.20% | −1.1% to −0.9% |
| Desk · 8×16 | 11 / 2 | 194.89 → 195.30 | +0.21% | −1.1% to −0.9% |
| Desk · 16×16 | 11 / 2 | 194.89 → 194.92 | +0.01% | 0% to +0.7% |
| Desk · 32×4 | 11 / 2 | 194.89 → 194.86 | −0.02% | −2.3% to −1.1% |
| Desk · 32×8 | 11 / 2 | 194.89 → 194.83 | −0.03% | +0.2% to +1.4% |
| Handheld · 16×8 | 9 / 2 | 13.49 → 13.49 | +0.01% | −0.7% |
| Handheld · 8×16 | 9 / 1 | 13.49 → 13.49 | −0.01% | −0.8% to −0.7% |
| Handheld · 16×16 | 9 / 1 | 13.49 → 13.48 | −0.09% | +2.9% |
| Handheld · 32×4 | 9 / 1 | 13.49 → 13.49 | −0.01% | −0.7% |
| Handheld · 32×8 | 9 / 1 | 13.49 → 13.49 | −0.04% | +2.6% to +2.7% |
| Integrated · 16×8 | 7 / 1 | 20.57 → 20.58 | +0.08% | −6.6% to −1.0% |
| Integrated · 8×16 | 7 / 1 | 20.57 → 20.58 | +0.05% | −6.6% to −0.9% |
| Integrated · 16×16 | 7 / 1 | 20.57 → 20.59 | +0.10% | −6.8% to −2.4% |
| Integrated · 32×4 | 7 / 1 | 20.57 → 20.58 | +0.05% | −1.8% to −1.4% |
| Integrated · 32×8 | 7 / 1 | 20.57 → 20.56 | −0.01% | −2.5% to −0.1% |

The second group of trials clamps once, reads the colours into shared memory before
the table barrier, or reads the previous lock value to decide whether to clear it.

| Host and trial | Runs | FPS | Change | Accumulation |
|---|---:|---:|---:|---:|
| Desk · 8×8, clamped once | 11 / 2 | 194.89 → 195.34 | +0.23% | −5.1% to −4.0% |
| Desk · 16×8, clamped once | 11 / 2 | 194.89 → 194.93 | +0.02% | −6.5% to −5.4% |
| Desk · 16×16, clamped once | 11 / 2 | 194.89 → 195.81 | +0.47% | −3.7% to −3.3% |
| Desk · 8×8, tiled colour | 11 / 2 | 194.89 → 195.12 | +0.12% | +0.7% to +1.4% |
| Desk · 16×8, tiled colour | 11 / 2 | 194.89 → 195.12 | +0.12% | −1.8% to −0.9% |
| Desk · 16×16, tiled colour | 11 / 2 | 194.89 → 194.85 | −0.02% | +2.5% to +3.3% |
| Desk · 8×8, test the lock | 11 / 2 | 194.89 → 195.01 | +0.06% | −0.7% to +0.5% |
| Desk · 8×8, one clamp and lock test | 11 / 2 | 194.89 → 195.05 | +0.08% | −4.9% to −4.4% |
| Handheld · 8×8, clamped once | 9 / 2 | 13.49 → 13.50 | +0.07% | −3.1% |
| Handheld · 16×8, clamped once | 9 / 2 | 13.49 → 13.50 | +0.09% | −3.8% |
| Handheld · 16×16, clamped once | 9 / 1 | 13.49 → 13.49 | −0.02% | −0.2% |
| Handheld · 8×8, tiled colour | 9 / 1 | 13.49 → 13.48 | −0.10% | +5.0% |
| Handheld · 16×8, tiled colour | 9 / 1 | 13.49 → 13.47 | −0.14% | +5.2% to +5.3% |
| Handheld · 16×16, tiled colour | 9 / 1 | 13.49 → 13.46 | −0.22% | +8.2% to +8.3% |
| Handheld · 8×8, test the lock | 9 / 1 | 13.49 → 13.49 | −0.03% | +0.1% |
| Handheld · 8×8, one clamp and lock test | 9 / 1 | 13.49 → 13.50 | +0.05% | −3.0% to −2.9% |
| Integrated · 8×8, clamped once | 7 / 2 | 20.57 → 20.59 | +0.10% | −5.4% to −5.0% |
| Integrated · 16×8, clamped once | 7 / 3 | 20.57 → 20.61 | +0.23% | −12.0% to −6.6% |
| Integrated · 16×16, clamped once | 7 / 1 | 20.57 → 20.61 | +0.22% | −11.7% to −8.0% |
| Integrated · 8×8, tiled colour | 7 / 1 | 20.57 → 20.54 | −0.11% | +3.4% to +4.0% |
| Integrated · 16×8, tiled colour | 7 / 1 | 20.57 → 20.56 | −0.01% | −4.4% to +1.5% |
| Integrated · 16×16, tiled colour | 7 / 1 | 20.57 → 20.58 | +0.06% | −4.2% to −0.2% |
| Integrated · 8×8, test the lock | 7 / 1 | 20.57 → 20.56 | −0.02% | −0.2% to +0.1% |
| Integrated · 8×8, one clamp and lock test | 7 / 1 | 20.57 → 20.58 | +0.09% | −5.6% to −5.0% |

## Table work

A separate set of runs held the single clamp fixed for each size. The one-weight
variants addressed the lane's coefficient directly. The strided loop still covered
the table in one turn on groups of 128, and worked on smaller groups as well.

| Host and trial | Runs | FPS | Change | Accumulation |
|---|---:|---:|---:|---:|
| Desk · 8×8, loop | 5 / 2 | 195.00 → 195.89 | +0.45% | −4.9% to −4.4% |
| Desk · 16×8, loop | 5 / 2 | 195.00 → 196.51 | +0.78% | −6.6% to −6.1% |
| Desk · 32×4, loop | 5 / 2 | 195.00 → 195.70 | +0.36% | −6.6% to −5.8% |
| Desk · 8×16, loop | 5 / 2 | 195.00 → 195.54 | +0.27% | −6.1% to −5.6% |
| Desk · 8×16, one weight | 5 / 2 | 195.00 → 195.82 | +0.42% | −6.1% to −5.4% |
| Desk · 32×4, one weight | 5 / 2 | 195.00 → 195.59 | +0.30% | −6.2% to −5.6% |
| Desk · 16×8, one weight | 5 / 2 | 195.00 → 195.93 | +0.48% | −6.2% to −5.6% |
| Handheld · 8×8, loop | 5 / 1 | 13.50 → 13.51 | +0.03% | −3.1% to −3.0% |
| Handheld · 16×8, loop | 5 / 2 | 13.50 → 13.51 | +0.05% | −3.8% |
| Handheld · 32×4, loop | 5 / 1 | 13.50 → 13.51 | +0.08% | −3.9% to −3.7% |
| Handheld · 8×16, loop | 5 / 1 | 13.50 → 13.51 | +0.06% | −3.9% |
| Handheld · 8×16, one weight | 5 / 1 | 13.50 → 13.51 | +0.09% | −4.3% |
| Handheld · 32×4, one weight | 5 / 1 | 13.50 → 13.51 | +0.08% | −4.2% to −4.1% |
| Handheld · 16×8, one weight | 5 / 2 | 13.50 → 13.51 | +0.08% | −4.2% |
| Integrated · 8×8, loop | 4 / 1 | 20.56 → 20.60 | +0.18% | −5.4% to −5.0% |
| Integrated · 16×8, loop | 4 / 2 | 20.56 → 20.51 | −0.24% | −12.0% to −5.2% |
| Integrated · 32×4, loop | 4 / 1 | 20.56 → 20.61 | +0.25% | −11.9% to −6.1% |
| Integrated · 8×16, loop | 4 / 1 | 20.56 → 20.61 | +0.25% | −12.2% to −6.5% |
| Integrated · 8×16, one weight | 4 / 1 | 20.56 → 20.62 | +0.26% | −12.4% to −6.9% |
| Integrated · 32×4, one weight | 4 / 1 | 20.56 → 20.61 | +0.22% | −12.1% to −6.5% |
| Integrated · 16×8, one weight | 4 / 2 | 20.56 → 20.61 | +0.25% | −12.3% to −7.0% |

## History and display

Across two runs the handheld counted 52.15 / 52.16 / 52.09 MB written per frame
by the upscaler as a whole. At 1,280 × 800 each RGBA16F output accounts for
8.192 MB of shader writes before compression. The [accumulator](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v1.1.4/sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_accumulate.h)
stores the same RGB in two outputs. One holds a lock in alpha and is sampled
next frame. In all three views the sprite pass composites in place into the
other and replaces alpha with transmittance at the affected pixels. Sharing
the same image would feed the next frame the sprites and a spurious lock.
No time is assigned to a version that breaks that contract.

## 16×8, single clamp, strided table

| Host | FPS | Change | Accumulation |
|---|---:|---:|---:|
| Desk | 194.89 → 194.93 | +0.02% | 0.218 / 0.222 / 0.230 → 0.206 / 0.208 / 0.217 |
| Handheld | 13.49 → 13.50 | +0.09% | 1.776 / 1.782 / 1.776 → 1.708 / 1.714 / 1.709 |
| Integrated | 20.57 → 20.61 | +0.23% | 0.995 / 0.998 / 1.822 → 0.875 / 0.878 / 1.702 |

| Host | Frame median | Frame p99 | Worst frame |
|---|---:|---:|---:|
| Desk | 5.027 / 5.494 / 4.624 → 5.033 / 5.447 / 4.710 | 10.705 / 11.262 / 10.077 → 11.051 / 11.203 / 10.045 | 14.273 / 16.451 / 13.535 → 13.667 / 15.756 / 14.200 |
| Handheld | 78.598 / 90.724 / 52.360 → 78.675 / 90.717 / 52.258 | 83.763 / 98.497 / 56.229 → 83.734 / 98.217 / 55.968 | 90.654 / 105.624 / 63.078 → 89.343 / 98.936 / 62.484 |
| Integrated | 44.470 / 51.187 / 50.529 → 44.378 / 51.078 / 50.437 | 47.626 / 53.992 / 52.292 → 47.320 / 54.138 / 52.141 | 48.903 / 55.762 / 52.855 → 48.187 / 56.664 / 52.740 |

| Host | Accumulation median | p99 | Worst |
|---|---:|---:|---:|
| Desk | 0.218 / 0.222 / 0.230 → 0.206 / 0.208 / 0.217 | 0.228 / 0.229 / 0.240 → 0.214 / 0.216 / 0.226 | 0.229 / 0.230 / 0.242 → 0.215 / 0.218 / 0.226 |
| Handheld | 1.776 / 1.782 / 1.776 → 1.708 / 1.714 / 1.709 | 1.791 / 1.785 / 1.781 → 1.723 / 1.718 / 1.713 | 1.795 / 1.787 / 1.785 → 1.724 / 1.720 / 1.715 |
| Integrated | 0.995 / 0.998 / 1.822 → 0.875 / 0.878 / 1.702 | 1.000 / 1.004 / 1.831 → 0.881 / 0.885 / 1.712 | 1.003 / 1.008 / 1.833 → 0.884 / 0.889 / 1.714 |

## 16×8, single clamp, one weight per lane

Each lane now indexes the table directly. The count of weights fixes the
number of lanes at compile time. Against the loop at 16×8 the difference
was within the desk's pass noise. Both AMD cards saved several microseconds.

| Host | Loop → direct index | p99 | Worst |
|---|---:|---:|---:|
| Desk | 0.204 / 0.207 / 0.216 → 0.205 / 0.208 / 0.216 | 0.213 / 0.216 / 0.225 → 0.215 / 0.216 / 0.225 | 0.215 / 0.218 / 0.227 → 0.216 / 0.216 / 0.225 |
| Handheld | 1.708 / 1.714 / 1.710 → 1.702 / 1.707 / 1.703 | 1.724 / 1.718 / 1.715 → 1.717 / 1.711 / 1.708 | 1.725 / 1.718 / 1.716 → 1.717 / 1.712 / 1.708 |
| Integrated | 0.876 / 0.878 / 1.728 → 0.872 / 0.875 / 1.695 | 0.944 / 0.900 / 1.806 → 0.881 / 0.889 / 1.740 | 1.006 / 0.917 / 1.900 → 0.883 / 0.894 / 1.775 |

The following comparison uses the original 8×8 program as its control.

| Host | FPS | Change | Accumulation |
|---|---:|---:|---:|
| Desk | 195.00 → 195.93 | +0.48% | 0.218 / 0.220 / 0.230 → 0.205 / 0.208 / 0.216 |
| Handheld | 13.50 → 13.51 | +0.08% | 1.776 / 1.782 / 1.777 → 1.702 / 1.707 / 1.703 |
| Integrated | 20.56 → 20.61 | +0.25% | 0.994 / 0.998 / 1.823 → 0.872 / 0.875 / 1.695 |

| Host | Frame median | Frame p99 | Worst frame |
|---|---:|---:|---:|
| Desk | 4.925 / 5.564 / 4.710 → 5.031 / 5.626 / 4.645 | 11.302 / 10.799 / 10.421 → 10.425 / 10.530 / 10.285 | 13.642 / 15.953 / 15.097 → 13.625 / 12.294 / 12.212 |
| Handheld | 78.591 / 90.670 / 52.293 → 78.764 / 90.459 / 52.236 | 88.109 / 99.132 / 60.044 → 85.844 / 104.297 / 57.739 | 90.227 / 103.737 / 60.578 → 87.679 / 105.304 / 58.819 |
| Integrated | 44.486 / 51.076 / 50.522 → 44.333 / 51.005 / 50.413 | 47.823 / 54.218 / 52.533 → 47.916 / 54.265 / 52.353 | 47.952 / 56.358 / 53.117 → 47.925 / 54.348 / 52.492 |

| Host | Accumulation median | p99 | Worst |
|---|---:|---:|---:|
| Desk | 0.218 / 0.220 / 0.230 → 0.205 / 0.208 / 0.216 | 0.227 / 0.228 / 0.240 → 0.215 / 0.216 / 0.225 | 0.229 / 0.230 / 0.240 → 0.216 / 0.216 / 0.225 |
| Handheld | 1.776 / 1.782 / 1.777 → 1.702 / 1.707 / 1.703 | 1.794 / 1.785 / 1.782 → 1.717 / 1.711 / 1.708 | 1.795 / 1.786 / 1.785 → 1.717 / 1.712 / 1.708 |
| Integrated | 0.994 / 0.998 / 1.823 → 0.872 / 0.875 / 1.695 | 1.003 / 1.005 / 1.831 → 0.881 / 0.889 / 1.740 | 1.021 / 1.014 / 1.832 → 0.883 / 0.894 / 1.775 |

The rendered channels against the original program matched in 100 frames across FSR
Quality and native size. A moving view at 865×545 left only one active pixel in the last
group. The incremental build peaked at 11.8 GiB. 5 host and 12 device tests passed.
The uniform floor compares the native reconstruction with the unscaled frame after
24 jittered frames with full and partial groups.
