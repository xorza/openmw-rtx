# Two images per hit — 2026-12-29

The release harness visited the ship, the ship at dawn and the guild, in that order.
A triple follows those views in milliseconds. Each run divides measured frames by total
wall time. Tables give the median of those rates, medians of the frame and GPU percentiles,
and the largest frame seen in each view across runs. A range spans the changes in the
three views. [Control runs and resolutions](2026-12-29-stage-traffic.md#repeated-controls)
apply throughout.

The runs column counts controls and trials in each row. The integrated card ran the
same FSR pass in all cases. The same timing check as in the linked controls applies.
All releases used the same trace extent and frame settings on each side of a pair.

## What crosses the boundary

The landing and the solid stage each received a triangle, barycentrics, origin, direction,
distance and cone width. Placement uses the three vertices and the two barycentric
coordinates. Material lookup needs the direction and width at the hit. The eye origin
can be reproduced exactly from the pixel and the camera. Parallax motion already has
the distance in the full precision surface channel. The water walk needs the distance
only until it reaches a solid, when the same word can take the footprint.

This removes one 16-byte texel per stored hit. At 1,280 × 720 a single full image holds
14.0625 MiB. With several indirect rays, keeping the solid for the next ray used to
require a second such image. The arena can alias other resources, so this is a count
of the live hit images at trace time. Actual memory traffic depends on the pixels hit
and the caches.

## Which hits

The first trials used the original landing list except where the early diffuse and
sheet variant is specified. The baseline is the branch start.

| Host and trial | Runs | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|---:|
| Desk · landing alone | 3 / 2 | 196.34 → 198.75 | +1.23% | −0.4% to −0.2% | −1.4% to −1.2% | −4.4% to −2.9% | −9.4% to −1.6% |
| Desk · both | 3 / 2 | 196.34 → 199.38 | +1.55% | −3.0% to −<0.1% | −1.9% to −1.3% | −4.6% to −3.0% | −9.6% to −1.7% |
| Desk · both, skip water misses | 3 / 2 | 196.34 → 198.81 | +1.26% | −3.0% to +1.2% | −1.7% to −1.3% | −4.6% to −2.7% | −9.7% to −1.6% |
| Desk · early list only | 3 / 2 | 196.34 → 197.92 | +0.80% | −<0.1% to +2.3% | −0.7% to −0.3% | −4.4% to −1.7% | −10.6% to −2.0% |
| Desk · both with early list | 3 / 2 | 196.34 → 200.01 | +1.87% | −3.3% to +1.0% | −2.2% to −2.1% | −7.4% to −4.2% | −14.6% to −3.9% |
| Desk · list and skip misses | 3 / 2 | 196.34 → 200.57 | +2.16% | −3.3% to −0.8% | −2.1% to −1.7% | −7.5% to −4.3% | −14.6% to −4.0% |
| Handheld · landing alone | 3 / 2 | 13.53 → 13.61 | +0.63% | −<0.1% to +0.6% | −1.6% to −0.3% | −2.2% to −1.4% | −1.8% to −0.9% |
| Handheld · both | 3 / 2 | 13.53 → 13.63 | +0.78% | −1.4% to −0.4% | −1.5% to −0.3% | −2.0% to −1.3% | −1.8% to −0.9% |
| Handheld · both, skip water misses | 3 / 2 | 13.53 → 13.64 | +0.80% | −1.4% to −0.4% | −1.5% to −0.2% | −2.2% to −1.4% | −1.8% to −0.9% |
| Handheld · early list only | 3 / 2 | 13.53 → 13.62 | +0.67% | −<0.1% to +0.1% | −0.4% to −<0.1% | −2.8% to −1.2% | −2.8% to −1.2% |
| Handheld · both with early list | 3 / 2 | 13.53 → 13.70 | +1.30% | −1.4% to −0.4% | −1.6% to −0.2% | −3.7% to −2.9% | −3.7% to −2.1% |
| Handheld · list and skip misses | 3 / 2 | 13.53 → 13.70 | +1.29% | −1.3% to −0.4% | −1.6% to −0.2% | −3.8% to −2.9% | −3.7% to −2.2% |
| Integrated · landing alone | 3 / 2 | 20.56 → 20.59 | +0.14% | −0.3% to +0.2% | −1.2% to +5.2% | −2.8% to −1.6% | −3.0% to −0.6% |
| Integrated · both | 3 / 1 | 20.56 → 20.64 | +0.37% | −1.1% to −0.5% | −1.6% to +5.3% | −2.9% to −1.6% | −3.1% to −0.7% |
| Integrated · both, skip water misses | 3 / 2 | 20.56 → 20.61 | +0.24% | −0.9% to −0.4% | −1.1% to +5.1% | −2.8% to −1.6% | −2.8% to −0.6% |
| Integrated · early list only | 3 / 2 | 20.56 → 20.74 | +0.87% | −0.3% to +0.2% | −0.2% to +0.2% | −3.3% to −2.5% | −5.0% to +0.2% |
| Integrated · both with early list | 3 / 1 | 20.56 → 20.79 | +1.11% | −1.1% to −0.4% | −1.1% to +5.1% | −6.5% to −4.0% | −7.2% to −0.5% |
| Integrated · list and skip misses | 3 / 2 | 20.56 → 20.80 | +1.14% | −0.8% to −0.5% | −1.0% to +5.0% | −6.6% to −4.0% | −7.4% to −0.5% |

Removing the origin from both kinds of hit kept the position exact on hits and
let a miss at the end of the water path leave the record untouched. The early
list variant used a frame-wide choice about whether to store glossy weights.
[The final list](2026-12-29-stage-traffic.md#one-word-per-landing) makes the
choice per draw.

## Field order and lifetime

The next control had the final list on both sides. The footprint can occupy the first
or last component of the direction image. Direct lighting can hold it through the shadow
queries, or read it after the queries. The other trials moved the load of the ray ahead
of the triangle, kept throughput across the queries or skipped a second sky leg when the
first already reached the sky.

| Host and trial | Runs | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|---:|
| Desk · last | 6 / 2 | 196.73 → 200.08 | +1.70% | −4.0% to +0.1% | −1.7% to −1.5% | −3.9% to −2.3% | −4.7% to −1.8% |
| Desk · first | 6 / 2 | 196.73 → 199.89 | +1.61% | −3.8% to −1.2% | −1.7% to −0.8% | −4.1% to −2.2% | −4.2% to −1.7% |
| Desk · last, reload | 6 / 2 | 196.73 → 200.24 | +1.78% | −4.3% to +0.9% | −7.7% to −5.2% | −4.3% to −2.6% | −5.1% to −2.0% |
| Desk · first, reload | 6 / 2 | 196.73 → 200.27 | +1.80% | −3.8% to +0.8% | −7.6% to −5.1% | −3.7% to −2.2% | −4.5% to −1.7% |
| Desk · ray first | 6 / 2 | 196.73 → 199.27 | +1.29% | −4.0% to +1.9% | −1.9% to −1.5% | −3.8% to −2.5% | −4.4% to −1.9% |
| Desk · ray first, reload | 6 / 2 | 196.73 → 200.11 | +1.72% | −4.1% to +1.5% | −7.3% to −4.7% | −3.6% to −2.4% | −4.3% to −1.7% |
| Desk · retain throughput | 6 / 2 | 196.73 → 199.21 | +1.26% | −4.0% to −1.2% | −1.8% to −1.7% | −3.7% to −2.3% | −4.4% to −1.8% |
| Desk · retain, reload | 6 / 2 | 196.73 → 199.46 | +1.39% | −4.0% to +0.4% | −1.6% to −1.1% | −3.9% to −2.2% | −4.5% to −1.7% |
| Desk · skip above water | 6 / 2 | 196.73 → 200.05 | +1.69% | −3.8% to −1.8% | −6.9% to −3.5% | −3.9% to −2.2% | −4.6% to −1.7% |
| Desk · skip, reload | 6 / 2 | 196.73 → 200.66 | +2.00% | −4.0% to −0.7% | −8.9% to −6.6% | −3.9% to −2.4% | −4.5% to −1.9% |
| Handheld · last | 6 / 2 | 13.58 → 13.66 | +0.57% | −1.4% to −0.5% | −1.3% to −0.8% | −1.7% to −0.4% | −1.1% to −0.9% |
| Handheld · first | 6 / 2 | 13.58 → 13.66 | +0.55% | −1.4% to −0.4% | −1.2% to −0.8% | −1.8% to −0.5% | −1.0% to −0.9% |
| Handheld · last, reload | 6 / 2 | 13.58 → 13.64 | +0.42% | −1.4% to −0.5% | −0.7% to +1.1% | −1.6% to −0.5% | −1.1% to −0.7% |
| Handheld · first, reload | 6 / 2 | 13.58 → 13.64 | +0.42% | −1.4% to −0.5% | −0.7% to +1.2% | −1.8% to −0.6% | −1.1% to −0.9% |
| Handheld · ray first | 6 / 2 | 13.58 → 13.67 | +0.59% | −1.4% to −0.5% | −1.4% to −0.8% | −1.7% to −0.4% | −1.0% to −0.8% |
| Handheld · ray first, reload | 6 / 2 | 13.58 → 13.65 | +0.45% | −1.4% to −0.4% | −0.6% to +0.5% | −1.7% to −0.5% | −1.1% to −0.9% |
| Handheld · retain throughput | 6 / 2 | 13.58 → 13.66 | +0.55% | −1.4% to −0.4% | −1.3% to −0.8% | −1.7% to −0.5% | −1.1% to −0.9% |
| Handheld · retain, reload | 6 / 2 | 13.58 → 13.64 | +0.43% | −1.4% to −0.5% | −0.8% to +1.2% | −1.6% to −0.5% | −1.2% to −0.9% |
| Handheld · skip above water | 6 / 2 | 13.58 → 13.66 | +0.57% | −1.4% to −0.5% | −1.4% to −1.0% | −1.7% to −0.5% | −1.1% to −0.8% |
| Handheld · skip, reload | 6 / 2 | 13.58 → 13.66 | +0.53% | −1.4% to −0.5% | −1.2% to +0.6% | −1.7% to −0.5% | −1.1% to −0.9% |
| Integrated · last | 6 / 2 | 20.74 → 20.74 | −0.03% | −1.5% to −0.8% | −1.1% to +5.1% | −1.5% to +1.9% | −2.6% to −0.5% |
| Integrated · first | 6 / 2 | 20.74 → 20.91 | +0.79% | −0.6% to −0.4% | −2.7% to −0.4% | −1.7% to +1.8% | −2.8% to −0.6% |
| Integrated · last, reload | 6 / 1 | 20.74 → 20.89 | +0.68% | −0.8% to −0.1% | −2.5% to −0.3% | −1.6% to +1.9% | −2.7% to −0.6% |
| Integrated · first, reload | 6 / 1 | 20.74 → 20.94 | +0.92% | −0.8% to −0.5% | −3.2% to −2.3% | −1.6% to +1.8% | −2.5% to −0.5% |
| Integrated · ray first | 6 / 2 | 20.74 → 20.74 | −0.03% | −0.6% to −0.3% | −1.1% to +5.1% | −1.7% to +1.8% | −3.0% to −0.6% |
| Integrated · ray first, reload | 6 / 2 | 20.74 → 20.87 | +0.62% | −0.7% to −0.4% | −2.3% to −0.4% | −1.5% to +1.8% | −2.7% to −0.6% |
| Integrated · retain throughput | 6 / 2 | 20.74 → 20.72 | −0.11% | −0.7% to −0.4% | −1.0% to +5.1% | −1.5% to +1.8% | −2.5% to −0.6% |
| Integrated · retain, reload | 6 / 1 | 20.74 → 20.88 | +0.64% | −0.6% to −0.2% | −2.4% to −0.6% | −1.5% to +1.8% | −2.5% to −0.6% |
| Integrated · skip above water | 6 / 2 | 20.74 → 20.87 | +0.59% | −0.7% to −0.3% | −2.0% to −0.4% | −1.5% to +1.8% | −2.6% to −0.6% |
| Integrated · skip, reload | 6 / 2 | 20.74 → 20.85 | +0.51% | −0.5% to −0.3% | −1.4% to −0.4% | −1.5% to +1.8% | −2.5% to −0.6% |

A last component held through traversal slowed direct lighting on the integrated
card. Putting the width first and reading it late recovered the loss. Keeping throughput
live lost ground on the desk and loading the ray before the triangle did not improve
all three devices.

## With the paired noise draws

Both sides used the final list and [paired noise reads](2026-12-29-blue-noise.md).
The control kept the original three images. First and last refer to the component of
the direction image. Both sky trials include the late read.

| Host and trial | Runs | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|---:|
| Desk · last | 5 / 2 | 198.33 → 201.58 | +1.64% | −4.1% to −0.7% | −2.3% to −1.8% | −4.1% to −2.8% | −5.4% to −2.1% |
| Desk · last, reload | 5 / 2 | 198.33 → 202.06 | +1.88% | −4.0% to −2.6% | −6.4% to −4.1% | −4.0% to −2.5% | −5.1% to −1.8% |
| Desk · first, reload | 5 / 2 | 198.33 → 201.87 | +1.78% | −3.8% to −2.3% | −6.8% to −4.0% | −4.0% to −2.2% | −4.7% to −1.8% |
| Desk · last, skip, reload | 5 / 2 | 198.33 → 202.26 | +1.98% | −3.8% to −2.2% | −8.2% to −5.5% | −3.9% to −2.4% | −5.1% to −1.7% |
| Desk · first, skip, reload | 5 / 2 | 198.33 → 202.37 | +2.03% | −4.5% to −3.8% | −8.2% to −5.3% | −4.1% to −2.4% | −5.0% to −1.6% |
| Handheld · last | 5 / 2 | 13.64 → 13.73 | +0.66% | −1.4% to −0.5% | −1.3% to −1.1% | −1.8% to −1.2% | −1.1% to −0.9% |
| Handheld · last, reload | 5 / 2 | 13.64 → 13.72 | +0.54% | −1.3% to −0.5% | −0.8% to +0.7% | −1.8% to −1.1% | −1.1% to −0.9% |
| Handheld · first, reload | 5 / 2 | 13.64 → 13.72 | +0.58% | −1.4% to −0.7% | −0.8% to +0.7% | −1.9% to −1.2% | −1.2% to −1.0% |
| Handheld · last, skip, reload | 5 / 2 | 13.64 → 13.72 | +0.54% | −1.4% to −0.5% | −0.6% to +0.2% | −1.8% to −1.1% | −1.1% to −0.9% |
| Handheld · first, skip, reload | 5 / 2 | 13.64 → 13.72 | +0.56% | −1.3% to −0.7% | −0.6% to +0.3% | −1.8% to −1.3% | −1.0% |
| Integrated · last | 5 / 2 | 20.81 → 20.82 | +0.04% | −0.8% to −0.5% | −2.0% to +5.0% | −1.7% to +1.9% | −2.6% to −0.6% |
| Integrated · last, reload | 5 / 2 | 20.81 → 20.95 | +0.65% | −0.7% to −0.5% | −2.4% to −0.7% | −1.6% to +1.9% | −2.6% to −0.6% |
| Integrated · first, reload | 5 / 2 | 20.81 → 21.02 | +1.01% | −0.7% to −0.6% | −3.5% to −2.7% | −1.6% to +1.8% | −2.7% to −0.5% |
| Integrated · last, skip, reload | 5 / 2 | 20.81 → 20.95 | +0.67% | −0.6% to −0.5% | −3.1% to +0.3% | −1.7% to +1.9% | −2.6% to −0.6% |
| Integrated · first, skip, reload | 5 / 1 | 20.81 → 21.01 | +0.95% | −0.8% to −0.5% | −3.2% to −2.6% | −1.6% to +1.9% | −2.5% to −0.5% |

With four rays, the early ones have separate storage and the last one takes the solid's place.

| Host and trial | Runs | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|---:|
| Desk · last, reload | 3 / 2 | 130.91 → 134.54 | +2.78% | −3.9% to −2.5% | −6.4% to −4.2% | −5.3% to −2.7% | −4.2% to −3.7% |
| Desk · first, reload | 3 / 2 | 130.91 → 134.66 | +2.87% | −4.5% to −4.0% | −6.8% to −3.9% | −5.2% to −3.1% | −4.1% to −4.0% |
| Desk · last, skip, reload | 3 / 2 | 130.91 → 134.78 | +2.96% | −4.2% to −3.9% | −8.2% to −6.1% | −5.2% to −2.7% | −4.4% to −3.8% |
| Desk · first, skip, reload | 3 / 2 | 130.91 → 134.66 | +2.86% | −4.4% to −3.7% | −8.3% to −6.3% | −5.2% to −2.6% | −4.3% to −3.8% |
| Handheld · last, reload | 2 / 1 | 6.91 → 6.97 | +0.87% | −0.6% to −0.4% | −0.8% to +2.1% | −1.8% to −1.3% | −1.6% to −0.7% |
| Handheld · first, reload | 2 / 1 | 6.91 → 6.97 | +0.93% | −0.7% to −0.5% | −0.9% to +2.1% | −2.1% to −1.4% | −1.7% to −0.6% |
| Handheld · last, skip, reload | 2 / 1 | 6.91 → 6.97 | +0.86% | −0.6% to −0.5% | −0.8% to +1.7% | −1.8% to −1.3% | −1.6% to −0.6% |
| Handheld · first, skip, reload | 2 / 1 | 6.91 → 6.97 | +0.91% | −0.7% to −0.5% | −0.8% to +1.6% | −1.9% to −1.4% | −1.6% to −0.6% |
| Integrated · last, reload | 6 / 1 | 10.83 → 10.92 | +0.85% | −0.6% to −0.1% | −2.4% to −0.9% | −1.5% to +1.9% | −2.7% to −0.6% |
| Integrated · first, reload | 6 / 2 | 10.83 → 10.94 | +1.04% | −0.7% to −0.6% | −3.4% to −2.8% | −1.5% to +1.9% | −2.7% to −0.6% |
| Integrated · last, skip, reload | 6 / 1 | 10.83 → 10.92 | +0.85% | −0.7% to −0.4% | −3.0% to +<0.1% | −1.5% to +1.9% | −2.7% to −0.6% |
| Integrated · first, skip, reload | 6 / 1 | 10.83 → 10.94 | +1.01% | −0.7% to −0.4% | −3.1% to −2.8% | −1.6% to +1.9% | −2.7% to −0.5% |

In the order desk / handheld / integrated, adding the explicit test for air above
the water to the first-component layout changed FPS by +0.247% / −0.018% / −0.062%
at one ray and −0.003% / −0.018% / −0.030% at four. The desk spent less time in direct lighting.
The extra branch did not deliver a repeatable gain across the frame.
The selected layout retains the original loop.

### First component, late read

| Host | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|
| Desk | 198.33 → 201.87 | +1.78% | 0.553 / 0.557 / 0.310 → 0.540 / 0.543 / 0.298 | 0.537 / 0.748 / 0.542 → 0.515 / 0.697 / 0.520 | 0.352 / 0.356 / 0.347 → 0.339 / 0.342 / 0.339 | 0.371 / 0.417 / 0.505 → 0.353 / 0.399 / 0.496 |
| Handheld | 13.64 → 13.72 | +0.58% | 10.527 / 10.447 / 4.385 → 10.456 / 10.379 / 4.326 | 10.998 / 19.994 / 8.725 → 10.941 / 19.828 / 8.790 | 13.211 / 13.014 / 7.931 → 13.036 / 12.854 / 7.784 | 10.577 / 12.297 / 10.053 → 10.455 / 12.180 / 9.953 |
| Integrated | 20.81 → 21.02 | +1.01% | 4.357 / 4.432 / 4.283 → 4.332 / 4.404 / 4.252 | 6.285 / 10.582 / 9.180 → 6.111 / 10.299 / 8.859 | 6.868 / 6.854 / 7.234 → 6.756 / 6.745 / 7.366 | 6.235 / 7.363 / 8.888 → 6.067 / 7.195 / 8.841 |

| Host | Frame median | Frame p99 | Worst frame |
|---|---:|---:|---:|
| Desk | 4.857 / 5.202 / 4.567 → 4.804 / 4.991 / 4.483 | 10.575 / 11.155 / 10.418 → 10.160 / 11.120 / 10.284 | 14.021 / 14.786 / 12.801 → 12.113 / 13.182 / 11.259 |
| Handheld | 77.742 / 89.866 / 51.772 → 77.209 / 89.004 / 51.590 | 82.991 / 97.434 / 55.302 → 82.430 / 97.489 / 55.478 | 88.490 / 104.427 / 61.509 → 89.132 / 101.815 / 58.803 |
| Integrated | 43.896 / 50.366 / 50.305 → 43.382 / 49.684 / 49.999 | 46.947 / 53.480 / 52.386 → 46.119 / 52.726 / 51.700 | 48.093 / 54.910 / 53.622 → 46.932 / 54.048 / 51.953 |

| Host | Direct median | p99 | Worst |
|---|---:|---:|---:|
| Desk | 0.537 / 0.748 / 0.542 → 0.515 / 0.697 / 0.520 | 0.569 / 0.787 / 0.562 → 0.549 / 0.733 / 0.538 | 0.726 / 0.801 / 0.738 → 0.566 / 0.744 / 0.547 |
| Handheld | 10.998 / 19.994 / 8.725 → 10.941 / 19.828 / 8.790 | 11.968 / 23.450 / 9.005 → 11.896 / 23.244 / 9.074 | 12.117 / 23.692 / 9.022 → 12.031 / 23.461 / 9.086 |
| Integrated | 6.285 / 10.582 / 9.180 → 6.111 / 10.299 / 8.859 | 6.421 / 10.745 / 9.381 → 6.269 / 10.465 / 9.043 | 6.461 / 10.779 / 9.437 → 6.298 / 10.499 / 9.098 |

Four rays.

| Host | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|
| Desk | 130.91 → 134.66 | +2.87% | 0.567 / 0.569 / 0.315 → 0.543 / 0.546 / 0.301 | 0.564 / 0.780 / 0.555 → 0.542 / 0.727 / 0.526 | 1.506 / 1.512 / 1.420 → 1.431 / 1.434 / 1.376 | 1.578 / 1.764 / 2.109 → 1.515 / 1.695 / 2.023 |
| Handheld | 6.91 → 6.97 | +0.93% | 10.461 / 10.478 / 4.426 → 10.391 / 10.403 / 4.403 | 10.929 / 21.433 / 8.851 → 10.851 / 21.234 / 9.040 | 52.569 / 59.141 / 32.333 → 51.443 / 58.318 / 31.894 | 43.016 / 50.284 / 42.299 → 42.287 / 49.693 / 42.058 |
| Integrated | 10.83 → 10.94 | +1.04% | 4.357 / 4.372 / 4.283 → 4.330 / 4.345 / 4.251 | 6.283 / 10.640 / 9.176 → 6.104 / 10.337 / 8.866 | 27.707 / 27.695 / 29.057 → 27.278 / 27.279 / 29.599 | 25.532 / 30.051 / 35.776 → 24.839 / 29.345 / 35.578 |

| Host | Frame median | Frame p99 | Worst frame |
|---|---:|---:|---:|
| Desk | 6.837 / 8.219 / 7.292 → 6.769 / 8.007 / 7.230 | 18.055 / 13.296 / 15.721 → 15.878 / 13.762 / 15.391 | 21.854 / 19.427 / 17.500 → 18.995 / 18.143 / 17.355 |
| Handheld | 150.786 / 175.130 / 108.245 → 148.261 / 173.250 / 107.963 | 165.275 / 183.815 / 112.856 → 164.202 / 182.294 / 112.764 | 165.481 / 184.311 / 113.205 → 164.202 / 182.294 / 112.764 |
| Integrated | 84.155 / 94.208 / 99.197 → 82.689 / 92.544 / 99.251 | 87.615 / 96.599 / 101.056 → 86.587 / 95.347 / 100.553 | 88.182 / 97.852 / 101.088 → 86.914 / 95.490 / 100.741 |

| Host | Direct median | p99 | Worst |
|---|---:|---:|---:|
| Desk | 0.564 / 0.780 / 0.555 → 0.542 / 0.727 / 0.526 | 0.584 / 0.803 / 0.577 → 0.560 / 0.756 / 0.547 | 0.777 / 0.823 / 0.583 → 0.563 / 0.762 / 0.557 |
| Handheld | 10.929 / 21.433 / 8.851 → 10.851 / 21.234 / 9.040 | 11.490 / 23.527 / 9.050 → 11.417 / 23.311 / 9.252 | 11.495 / 23.531 / 9.052 → 11.417 / 23.311 / 9.252 |
| Integrated | 6.283 / 10.640 / 9.176 → 6.104 / 10.337 / 8.866 | 6.448 / 10.797 / 9.401 → 6.251 / 10.502 / 9.121 | 7.071 / 10.810 / 9.422 → 6.270 / 10.528 / 9.130 |

On the handheld the guild traded a longer direct pass for shorter bounces.
The single-ray run changed direct lighting by +0.7%
and the frame median by −0.4%.
At four rays the corresponding changes were +2.1%
and −0.3%.

### Traffic

On the desk, the pinned modules had the following counts of image read and write
instructions. The counts include alternative paths. Texture sample and ray query
sites stayed unchanged.

| Pass | Reads | Writes |
|---|---:|---:|
| Visibility | 11 → 9 | 27 → 24 |
| Direct | 16 → 15 | 17 → 17 |
| Bounce | 15 → 14 | 13 → 11 |
| Landing | 12 → 10 | 3 → 3 |

Handheld counters per frame in separate runs for reads and writes. Size is in
decimal MB. Instruction counters are millions of instructions.

| Pass | Counter, millions | Before | After | Change |
|---|---:|---:|---:|---:|
| trace | VRAM read size | 10.291 / 10.415 / 4.587 | 9.608 / 9.750 / 4.246 | −7.4% to −6.4% |
| trace | VRAM write size | 99.768 / 99.956 / 104.874 | 89.918 / 90.077 / 92.934 | −11.4% to −9.9% |
| trace | VMEM Load Instructions | 2.435 / 2.461 / 0.953 | 2.435 / 2.461 / 0.953 | 0% |
| trace | VMEM Store Instructions | 0.251 / 0.251 / 0.249 | 0.237 / 0.237 / 0.235 | −5.8% to −5.3% |
| direct | VRAM read size | 67.483 / 135.824 / 59.859 | 65.354 / 135.446 / 57.290 | −4.3% to −0.3% |
| direct | VRAM write size | 47.994 / 49.524 / 53.512 | 47.997 / 49.537 / 53.527 | +<0.1% |
| direct | VMEM Load Instructions | 2.444 / 5.036 / 1.883 | 2.444 / 5.036 / 1.883 | 0% |
| direct | VMEM Store Instructions | 0.134 / 0.134 / 0.145 | 0.134 / 0.134 / 0.145 | 0% |
| bounce | VRAM read size | 202.559 / 212.251 / 60.030 | 190.803 / 200.546 / 48.143 | −19.8% to −5.5% |
| bounce | VRAM write size | 32.141 / 32.124 / 37.816 | 24.958 / 24.949 / 25.988 | −31.3% to −22.3% |
| bounce | VMEM Load Instructions | 2.878 / 3.561 / 1.865 | 2.865 / 3.548 / 1.851 | −0.8% to −0.4% |
| bounce | VMEM Store Instructions | 0.100 / 0.100 / 0.090 | 0.088 / 0.088 / 0.075 | −16.1% to −12.6% |
| landing | VRAM read size | 255.759 / 280.721 / 90.456 | 240.219 / 264.915 / 79.599 | −12.0% to −5.6% |
| landing | VRAM write size | 12.888 / 12.830 / 14.009 | 12.899 / 12.839 / 13.970 | −0.3% to +0.1% |
| landing | VMEM Load Instructions | 2.132 / 2.691 / 1.987 | 2.124 / 2.689 / 1.973 | −0.7% to −0.1% |
| landing | VMEM Store Instructions | 0.014 / 0.014 / 0.028 | 0.014 / 0.014 / 0.028 | 0% |
| trace+direct+bounce+landing | VRAM read size | 536.092 / 639.211 / 214.932 | 505.985 / 610.657 / 189.278 | −11.9% to −4.5% |
| trace+direct+bounce+landing | VRAM write size | 192.792 / 194.434 / 210.211 | 175.772 / 177.403 / 186.420 | −11.3% to −8.8% |
| trace+direct+bounce+landing | VMEM Load Instructions | 9.889 / 13.749 / 6.688 | 9.868 / 13.734 / 6.660 | −0.4% to −0.1% |
| trace+direct+bounce+landing | VMEM Store Instructions | 0.499 / 0.499 / 0.512 | 0.473 / 0.473 / 0.483 | −5.7% to −5.2% |

Summing the measured passes gives the following change for the hit record alone.
The hardware counted reads and writes in separate runs. The values include the
effects of caches and compression.

| MB / frame | Before | After | Saved | Change |
|---|---:|---:|---:|---:|
| writes | 489.8 / 491.5 / 401.9 | 471.6 / 473.4 / 378.1 | 18.2 / 18.1 / 23.8 | −3.72% / −3.69% / −5.92% |
| reads | 1001.1 / 1159.6 / 525.8 | 970.1 / 1130.5 / 500.2 | 31.0 / 29.1 / 25.6 | −3.10% / −2.51% / −4.88% |
| total | 1490.9 / 1651.2 / 927.8 | 1441.6 / 1604.0 / 878.3 | 49.2 / 47.2 / 49.4 | −3.30% / −2.86% / −5.33% |

### Against the branch start

These runs include the landing list, paired noise reads and compact hit together.
The first three were vanilla, the last the Repack on the desk with longer samples.

| Host | FPS | Change | Visibility | Direct | Bounce | Landing |
|---|---:|---:|---:|---:|---:|---:|
| Desk | 194.55 → 201.46 | +3.55% | 0.544 / 0.548 / 0.311 → 0.534 / 0.538 / 0.299 | 0.565 / 0.787 / 0.568 → 0.516 / 0.701 / 0.520 | 0.374 / 0.376 / 0.358 → 0.341 / 0.343 / 0.339 | 0.413 / 0.455 / 0.517 → 0.354 / 0.402 / 0.497 |
| Handheld | 13.53 → 13.73 | +1.51% | 10.482 / 10.401 / 4.377 → 10.413 / 10.339 / 4.315 | 11.114 / 20.178 / 8.728 → 10.946 / 19.861 / 8.798 | 14.191 / 13.245 / 8.081 → 13.719 / 12.783 / 7.780 | 10.849 / 12.444 / 10.362 → 10.481 / 12.161 / 9.989 |
| Integrated | 20.58 → 21.01 | +2.12% | 4.358 / 4.459 / 4.285 → 4.330 / 4.431 / 4.263 | 6.329 / 10.628 / 9.212 → 6.122 / 10.277 / 8.828 | 7.175 / 7.155 / 7.357 → 6.767 / 6.747 / 7.387 | 6.561 / 7.683 / 8.890 → 6.081 / 7.201 / 8.841 |
| Desk · Repack | 129.79 → 130.70 | +0.70% | 0.545 / 0.540 / 0.391 → 0.539 / 0.534 / 0.373 | 0.545 / 0.736 / 0.732 → 0.499 / 0.664 / 0.667 | 0.428 / 0.429 / 0.510 → 0.396 / 0.397 / 0.489 | 0.586 / 0.637 / 0.810 → 0.462 / 0.525 / 0.778 |

| Host | Frame median | Frame p99 | Worst frame |
|---|---:|---:|---:|
| Desk | 4.949 / 5.319 / 4.720 → 4.856 / 5.087 / 4.514 | 11.336 / 11.083 / 10.734 → 10.401 / 10.799 / 10.021 | 14.010 / 14.370 / 12.929 → 13.505 / 13.223 / 13.931 |
| Handheld | 78.899 / 90.160 / 52.212 → 77.420 / 88.362 / 51.551 | 85.248 / 98.239 / 55.544 → 84.638 / 97.801 / 54.617 | 89.005 / 102.705 / 61.703 → 88.212 / 98.252 / 61.015 |
| Integrated | 44.590 / 51.126 / 50.472 → 43.450 / 49.683 / 49.972 | 47.589 / 54.283 / 52.084 → 46.627 / 52.489 / 51.916 | 48.995 / 57.743 / 53.182 → 47.840 / 54.254 / 52.089 |
| Desk · Repack | 8.570 / 8.824 / 5.336 → 8.640 / 8.668 / 5.234 | 11.566 / 11.807 / 11.467 → 11.566 / 11.611 / 9.315 | 13.842 / 14.363 / 16.145 → 14.137 / 12.546 / 14.040 |

The three changes together gave the following handheld traffic against the
branch start over the same three views. Each direction used two controls
surrounding the trials. Each measured 46 frames per view.

| MB / frame | Before | After | Saved | Change |
|---|---:|---:|---:|---:|
| writes | 509.4 / 511.0 / 425.7 | 471.6 / 473.4 / 378.1 | 37.8 / 37.6 / 47.6 | −7.42% / −7.36% / −11.18% |
| reads | 1080.0 / 1248.5 / 562.0 | 970.1 / 1130.5 / 500.2 | 109.9 / 117.9 / 61.8 | −10.18% / −9.45% / −11.00% |
| total | 1589.3 / 1759.5 / 987.7 | 1441.6 / 1604.0 / 878.3 | 147.7 / 155.6 / 109.4 | −9.29% / −8.84% / −11.08% |

The views have equal frame counts. Together their measured reads fell 10.02% and
writes fell 8.51%. The total fell from 1,445.5 to 1,308.0 MB per frame, or 9.52%.
Between the two controls the largest change in either direction was below 0.21%.

With PBR textures the same three changes reduced handheld traffic from
1,731.1 to 1,585.9 MB per frame (8.39%). Both builds ran twice per counter
at 46 frames per view. These measurements precede the separate
[FSR accumulation trials](2026-12-29-fsr-accumulation.md).

| MB / frame | Before | After | Saved | Change |
|---|---:|---:|---:|---:|
| writes | 574.3 / 575.4 / 488.6 | 538.1 / 539.3 / 449.9 | 36.2 / 36.1 / 38.8 | −6.30% / −6.27% / −7.93% |
| reads | 1292.3 / 1502.7 / 759.9 | 1173.9 / 1373.5 / 682.8 | 118.4 / 129.1 / 77.1 | −9.16% / −8.59% / −10.14% |
| total | 1866.6 / 2078.1 / 1248.5 | 1712.0 / 1912.9 / 1132.7 | 154.6 / 165.2 / 115.8 | −8.28% / −7.95% / −9.28% |

The proposed shaders matched all rendered channels on 135 raw and 120 reconstructed
frames. Cases included the armed eye, a waterline, a submerged view, two and four
rays with mapped materials, the Repack with shader variants off, GI off, FSR and DLSS.
Material and texture slots differed with arrival order on some guild frames. The
harness reported the same scene and trace. The stage tests also checked odd widths
and the storage for zero, one, two and four rays. The incremental test build peaked at
9.0 GiB. 2 host tests and 66 device tests passed.

## Other stage slots

A pane reads the half-precision lift behind it before it writes the final Night-Eye
contribution. Putting the intermediate in that final channel moved pixels. At 957 × 539,
exposure 1 and Night-Eye 81, 4 and 2 pixels on the ship and 34 and 32 in the guild
changed by one code value on two successive frames. The same counts held with a
selection, a boolean mix, two separate stores and a store without the explicit half
conversion. The four frames with Night-Eye off agreed. The cause of the rounding
difference is unresolved. None of these forms qualifies for timing.

Guarding the original integer stores or reusing the four-word bounce slot preserved
the channel hashes on all 27 three-ray frames. Each pair tests a store only on
layered pixels, then the extra condition that Night-Eye contribute.

| Host and trial | Runs | FPS | Change | Visibility | Direct | Panes |
|---|---:|---:|---:|---:|---:|---:|
| Desk · layered | 3 / 2 | 195.77 → 195.76 | −0.01% | +0.3% to +2.0% | −0.6% to −0.3% | 0% to +0.7% |
| Desk · layered and lit | 3 / 2 | 195.77 → 195.87 | +0.05% | −<0.1% to +1.7% | −0.6% to −0.4% | −0.9% to 0% |
| Desk · reuse | 3 / 2 | 195.77 → 195.45 | −0.16% | 0% to +2.4% | −0.5% to −0.4% | 0% to +1.3% |
| Desk · reuse when lit | 3 / 2 | 195.77 → 195.80 | +0.01% | +0.3% to +1.9% | −0.6% to −0.5% | −0.9% to 0% |
| Handheld · layered | 3 / 2 | 13.45 → 13.46 | +0.06% | −<0.1% to +<0.1% | −0.5% to −0.3% | −0.1% to +0.1% |
| Handheld · layered and lit | 3 / 2 | 13.45 → 13.45 | +0.03% | −<0.1% to +0.1% | −0.4% to −0.3% | −1.6% to +0.3% |
| Handheld · reuse | 3 / 2 | 13.45 → 13.46 | +0.06% | +<0.1% to +0.1% | −0.5% to −0.3% | −0.4% to +0.3% |
| Handheld · reuse when lit | 3 / 2 | 13.45 → 13.46 | +0.05% | −<0.1% to +<0.1% | −0.4% to −0.3% | −1.6% to +0.5% |
| Integrated · layered | 2 / 1 | 20.56 → 20.57 | +0.05% | +<0.1% to +0.1% | −0.4% to −0.2% | −0.6% to +0.9% |
| Integrated · layered and lit | 2 / 2 | 20.56 → 20.57 | +0.04% | −0.2% to +<0.1% | −0.3% | −0.7% to +0.1% |
| Integrated · reuse | 2 / 2 | 20.56 → 20.58 | +0.10% | −<0.1% to +<0.1% | −0.4% to −0.2% | +0.1% to +0.5% |
| Integrated · reuse when lit | 2 / 2 | 20.56 → 20.58 | +0.10% | −0.3% to +0.1% | −0.4% | −0.9% to +0.1% |

The conditional writes helped direct lighting slightly, but the largest handheld FPS
gain was 0.06% and visibility on the desk became up to 2.4% slower. All four versions
still produce and consume the final light channel when Night-Eye is off.

## Which turns of a query loop to execute

The direct and end-of-path loops both visit four possible legs. A dry scene has no
second leg through water. A bit set per lane can name only the turns that trace
anything. With a subgroup union, every lane visits the same turns. The guard variant
uses that union to skip inactive turns of the original four-turn loop. All four trials
matched the 27 three-ray frames.

| Host and trial | Runs | FPS | Change | Direct | Landing | Panes |
|---|---:|---:|---:|---:|---:|---:|
| Desk · dry scene | 3 / 2 | 196.23 → 197.42 | +0.60% | −4.7% to +0.1% | −0.2% to +0.6% | −0.5% to +0.4% |
| Desk · per lane | 3 / 2 | 196.23 → 198.72 | +1.27% | −6.0% to −3.5% | −0.6% to +0.6% | −1.6% to +1.2% |
| Desk · subgroup | 3 / 2 | 196.23 → 197.41 | +0.60% | −4.8% to −3.0% | −0.6% to −0.2% | −2.1% to +1.8% |
| Desk · subgroup guard | 3 / 2 | 196.23 → 197.71 | +0.76% | −3.9% to −2.1% | −0.1% to +0.2% | −1.6% to +1.8% |
| Handheld · dry scene | 3 / 2 | 13.53 → 13.53 | +<0.01% | −0.5% to +<0.1% | +<0.1% to +0.1% | −0.3% to +0.3% |
| Handheld · per lane | 3 / 2 | 13.53 → 13.54 | +0.10% | −0.2% to +2.5% | −4.1% to −0.4% | −0.3% to +3.9% |
| Handheld · subgroup | 3 / 2 | 13.53 → 13.41 | −0.85% | +4.5% to +5.6% | −0.6% to −0.2% | −0.4% to +1.3% |
| Handheld · subgroup guard | 3 / 2 | 13.53 → 13.40 | −0.92% | +4.6% to +5.8% | −0.5% to −0.2% | −0.3% to +1.5% |
| Integrated · dry scene | 5 / 1 | 20.49 → 20.50 | +0.06% | −0.2% to +<0.1% | −0.1% to +<0.1% | −0.2% to +0.3% |
| Integrated · per lane | 5 / 2 | 20.49 → 20.27 | −1.05% | −2.1% to +8.7% | −2.1% to +14.1% | −15.6% to +2.7% |
| Integrated · subgroup | 5 / 2 | 20.49 → 20.04 | −2.21% | +1.5% to +13.2% | +1.6% to +11.5% | −15.4% to −2.5% |
| Integrated · subgroup guard | 5 / 2 | 20.49 → 20.59 | +0.48% | −2.8% to −1.2% | +0.1% to +0.7% | −17.7% to −0.6% |

The per-lane loop sped up direct light on the desk, with no clear gain at a
landing. Both ways of skipping empty turns across the subgroup cost at least
4.5% of direct light on the handheld. The separate direct-light trials keep
the landing loop fixed.
