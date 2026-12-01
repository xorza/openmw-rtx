# The temporal filters' gathers and tiles, measured

2026-12-01. What the denoiser's and the upscaler's kernels came to on a low-end AMD integrated GPU's Mesa driver,
compiled under drm-shim: instructions, a wave's registers and the shared memory a workgroup declares.

| kernel | instructions before | after | registers before | after | shared bytes before | after |
|---|---|---|---|---|---|---|
| `shadow-tiles` | 2472 | 2021 | 56 | 48 | 2048 | 2048 |
| `shadow-tiles-fraction` | 2829 | 2378 | 80 | 80 | 5120 | 5120 |
| `fsr inputs` | 1313 | 808 | 64 | 48 | 0 | 1024 |
| `accumulate-clamp` | 3659 | 3573 | 168 | 168 | 11264 | 11264 |
| `accumulate-clamp-ring` | 4471 | 3855 | 168 | 168 | 11264 | 11264 |
| `accumulate-clamp-no-fill` | 3062 | 2981 | 128 | 128 | 9216 | 9216 |
| `accumulate-clamp-ring-no-fill` | 3862 | 4049 | 128 | 128 | 9216 | 9216 |
| `atrous-no-fill` | 2580 | 2564 | 96 | 96 | 7168 | 6144 |
| `atrous-wide-compose` | 3420 | 3405 | 96 | 96 | 7168 | 6144 |
| `history clamp` | 1482 | 1450 | 64 | 64 | 4096 | 4096 |
| `specular` | 1800 | 1770 | 64 | 64 | 0 | 0 |
| `pane` | 1648 | 1627 | 56 | 56 | 0 | 0 |
| `bloom halve` | 245 | 185 | 48 | 48 | 0 | 0 |

What each is:

- **The shadow's nearest tap by the accumulator's match**: the temporal half of the shadow denoiser rebuilt the
  plane of the pixel's surface and tested the frame before's surface at its history's nearest texel, which is one
  of the four the accumulator matched for the same footprint. Read off that match it binds two images fewer and
  takes no eye.
- **The upscaler's depths a workgroup**: a depth is a ray rebuilt through the eye that saw its surface, and FSR's
  nearest depth read nine a pixel. A square of the workgroup and its ring, filled once, is a hundred depths for
  sixty-four pixels where there were 576.
- **The clamp's square in its ring's loop**, of the surface the ring's flag was read off, where a loop of its own
  behind a barrier read the flag back and loaded the surface again.
- **A tile's flag in a sign**: 576 bytes of the wavelet's first tile and of the history clamp's square, which RADV
  rounds to its next 1024.

**The match first and the history after.** Each tap's history is loaded once, tested for what its filter keeps of it
and summed; tested in the match it was loaded again to be summed. In one loop with the match, the plane and its two
eyes stood live beside a filter's sums: `accumulate` 80 → 96 registers, `accumulate-no-fill` 72 → 80, `specular`
64 → 72. With the match in a loop of its own ahead of the sums no kernel's registers moved.

No vanilla picture of 84 moves with the upscaler off, none of five under FSR, and ten pairs repeat.

## A filter's eye of a pixel

A filter rebuilds a tap's point along the ray of the eye that saw it, the world's or the arms', which differ by
the image plane's extents and a pixel's angle, seven numbers of a camera's nineteen. Selecting those seven into the
world's eye (`eyeOfPixel`), where one of two cameras was selected whole a tap, on RADV under drm-shim:

| kernel | instructions before | after | registers before | after |
|---|---|---|---|---|
| `accumulate` | 4527 | 4424 | 80 | 72 |
| `accumulate-no-fill` | 3775 | 3668 | 72 | 64 |
| `atrous-narrow` | 1504 | 1464 | 80 | 64 |
| `atrous-compose` | 1801 | 1761 | 80 | 64 |
| `specular` | 1759 | 1561 | 64 | 48 |
| `pane` | 1622 | 1577 | 56 | 40 |
| `fsr inputs` | 808 | 764 | 48 | 32 |
| `shadow-filter-2-both` | 1918 | 1813 | 128 | 128 |

**The trace keeps its eye selected whole.** With the pair itself held as a camera and the arms' seven numbers, the
trace's kernels held seven registers more through their walks: what of a pixel's ray no longer depended on which
eye cast it was hoisted over the peel's loop and kept live through it (`./omw kernels --liveness`, the values the
loop's entry gained), `panes` 182 to 189 before scheduling and three of its tuples a tier up, `visibility` 109 to
116, both past their ceilings. So the frame's block keeps two cameras, and the filters alone select the seven.

On the handheld at 1280x800 under FSR, a zone's median in milliseconds before and after, at the ship, the guild and
the crystal:

| zone | before | after |
|---|---|---|
| `filter0` | 2.661, 2.833, 2.174 | 2.593, 2.766, 2.147 |
| `filter1` | 1.027, 1.167, 1.171 | 0.907, 1.031, 1.032 |
| `filter2` | 1.034, 1.172, 1.177 | 0.909, 1.030, 1.032 |
| `filter3` | 1.312, 1.261, 1.298 | 1.218, 1.098, 1.145 |
| `shadow` | 1.802, 1.791, 1.673 | 1.720, 1.666, 1.558 |
| `temporal` | 1.882, 1.807, 1.507 | 1.777, 1.702, 1.454 |
| `clamp` | 3.321, 3.358, 3.262 | 3.287, 3.321, 3.227 |
| the frame | 83.52, 54.17, 68.42 | 82.93, 53.35, 67.66 |

## On the cards

The handheld at 1280x800 under FSR, 300 frames a place, a zone's median in milliseconds at the ship, the guild and
the crystal, before and after:

| zone | before | after |
|---|---|---|
| `clamp` | 3.620, 3.640, 3.541 | 3.322, 3.359, 3.263 |
| `upscale` | 3.037, 2.950, 3.003 | 2.847, 2.760, 2.828 |
| `filter0` | 2.701, 2.879, 2.205 | 2.662, 2.833, 2.174 |
| `temporal` | 1.887, 1.813, 1.514 | 1.885, 1.807, 1.505 |
| `shadow` | 1.802, 1.791, 1.673 | 1.803, 1.791, 1.673 |
| the frame | 84.45, 54.65, 68.95 | 83.90, 54.17, 68.41 |

The clamp's one loop is 8% of its zone and the upscaler's depths 6% of its own; the shadow's lighter temporal half
moved its zone by nothing, the zone being its filter's levels. A low-end AMD integrated GPU under AMD's Windows
driver at 1280x720: the frame 61.67, 48.50, 61.05 before and 61.37, 47.85, 60.32 after. A high-end NVIDIA laptop
GPU under FSR at 1280x800, whose driver trades shared memory for registers: `upscale` 0.210 ms without the depths'
square and 0.195 with it, two legs each side.

## The layers' span at a slow frame

The glossy and the pane filters keep `LAYER_HISTORY_SECONDS` and 32 frames at the most
(`docs/architecture.md`, "The glossy and the pane histories span half a second and at most 32 frames"): 32 at 60
frames a second, 16 at 30, 6 at 12. The harness counts a frame a sixtieth on any card, so the handheld's six frames
are `./omw release noise --ab=layer-history-seconds=0.5333,0.1 --still`, on a high-end NVIDIA laptop GPU, the
frame's noise as a mean, 32 frames against 6:

| content, suite | place | still | strafed | walked |
|---|---|---|---|---|
| vanilla, noise | the pier, the pond | no change | no change | no change |
| vanilla, noise | the guild | 0.72, 0.73 | 0.94, 1.00 | 1.01, 1.06 |
| vanilla, bounce | the guild | 0.72, 0.73 | 0.93, 0.99 | 1.01, 1.05 |
| vanilla, bounce | the planter, the yurt, the chamber | no change | no change | no change |
| PBR replacers, noise | the pier | 0.99, 1.09 | 1.66, 1.86 | 1.47, 1.71 |
| PBR replacers, noise | the pond | 0.90, 0.92 | 1.29, 1.42 | 1.22, 1.35 |
| PBR replacers, noise | the guild | 0.91, 0.94 | 1.28, 1.51 | 1.38, 1.51 |

Vanilla content has a lobe nowhere, so only its see-through layers' filter shortens: the guild alone, by 1 to 6%.
Mapped content's glossy filter shortens everywhere: 2 to 10% standing, 9 to 18% moving, its p99 by up to 19%, and
its bias falls where the noise rises (the guild strafed 1.40 to 1.23), a shorter history lagging less. No firefly
count moved. Every leg of every run stays under the suite's bar on both sides, as clean as the 16 frames averaged
standing and the 13 moving, so the span stays.
