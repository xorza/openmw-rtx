# Blends as panes by what a cut misstates, and decals as paint: what they cost — 2026-11-30

Base `af9ae52922` against the working tree that makes a blend a pane where a cut misstates much of its texture and
folds a layer lying on a solid into it as paint (`docs/architecture.md`, "A blend is a pane where a cut misstates much
of its texture" and "A layer that lies on the solid behind it is that solid's paint"). Each host a warm-up leg a side,
then legs a side in turn; medians of the legs' medians, in ms.

## Frame

| place | desk (3 legs) | handheld (2) | AMD iGPU (2) |
|---|---|---|---|
| `seyda-neen-ship` | 5.95 → 5.99 | 83.17 → 83.35 | 64.56 → 63.82 |
| `seyda-neen-ship-dawn` | 6.28 → 6.32 | | |
| `balmora-mages-guild` | 5.39 → 5.37 | 55.26 → 55.25 | 49.92 → 48.92 |
| `red-mountain-crater` | 5.29 → 5.30 | 69.87 → 70.03 | 54.16 → 52.54 |
| `andrano-tomb` | 4.54 → 4.58 | 38.09 → 38.35 | 36.03 → 35.83 |
| `dubdilla-crystal` | 4.94 → 6.52 | 51.11 → 82.59 | 49.05 → 72.55 |
| M[FR] `seyda-neen-ship` | | 107.22 → 106.61 | 82.98 → 83.14 |
| M[FR] `ember-keep-shafts` | | 93.28 → 93.17 | 78.10 → 77.36 |

`dubdilla-crystal` is the crystal three quarters of the frame wide, once a mask and now a pane: its `panes` zone
0 → 1.03 on the desk, 0 → 20.0 on the handheld and 0 → 14.6 on the iGPU, the trace's 0.31 → 0.68, 4.13 → 9.03 and
3.03 → 6.66, the landing a quarter to a half up. Elsewhere `direct`, which the paint stage is timed in, moved 0.01 to
0.02 on the desk.

## Registers

Each trace kernel's statistics as its driver reports them, base → candidate, where they moved: the eye's stage with
the maps 80 and 1152 bytes of shared memory → 94 and none on the desk, 96 → 109 (112 with a sea) on the iGPU, and as it
was on the handheld; the paint stage 80 (384 bytes of shared memory with the maps) on the desk and 96 on the other two;
`panes` with a sea and the maps 248–251 → 253 on the iGPU. No kernel holds scratch on any of them.

## A material pane's layers lit by rays of their own

At `dubdilla-crystal` a pixel that meets a layer meets two at the median, the crystal's near and far faces, and four,
six or eight on a third of them, ten at the most; 2.88 of them on average are lit by rays of their own under
`PEEL_LAYERS`. Elsewhere a layered pixel meets one: all of `andrano-tomb`'s, 98.5% of `seyda-neen-ship`'s and 94.5% of
`balmora-mages-guild`'s. Lighting a material pane (`MATERIAL_TRANSLUCENT`) by its own rays only while it is among the
first one or two layers, and those past it out of the froxels as the layers past `PEEL_LAYERS` are, a faded actor
kept at four:

| place | layers lit by rays | desk frame (3 legs) | desk `panes` | handheld frame (2 legs) | handheld `panes` |
|---|---|---|---|---|---|
| `dubdilla-crystal` | 4 | 6.44 | 1.02 | 82.42 | 19.98 |
| | 2 | 6.29 | 0.81 | 78.75 | 16.32 |
| | 1 | 6.19 | 0.70 | 76.77 | 14.35 |
| `balmora-mages-guild` | 4 | 5.33 | 0.122 | 55.03 | 1.69 |
| | 1 | 5.32 | 0.117 | 54.95 | 1.61 |

A fifth of what the pane costs the crystal on either host; the trace, the direct light and the landing do not move.
Shot with the upscaler off against four: two moves the crystal by 0.09 of 255 on average, one by 0.16, its shards
behind the near crystal brighter by up to 105, which the froxels light without their own shadow.

## Where the layers' stage spends the crystal, at two layers lit by rays

`panes` at `dubdilla-crystal` with `PANE_RAY_LAYERS` at two, each step taken out of the stage in turn: the layers'
rays seen out of the froxels; then no light drawn; then no surface resolved and no medium in front; then no opacity
read and no motion. What is left is the walk, the eye's queries and their candidates' cuts, and the stage's loads and
stores.

| step | desk (3 legs) | handheld (1 leg) |
|---|---|---|
| the first two layers' rays | 0.256 | 5.67 |
| the light drawn | 0.020 | 0.36 |
| the surface resolved, the medium in front | 0.003 | 2.53 |
| the opacity read, the motion | 0.011 | 0.36 |
| the walk | 0.518 | 7.40 |
| `panes` | 0.809 | 16.31 |

The trace walks the same layers before it, weighing each by its opacity, and gained 0.37 on the desk and 4.9 on the
handheld at this place: the walk twice is 0.89 and 12.3 of the crystal's cost.

## One traversal keeping the layers ahead

The trace's peel and the layers' stage, each traversal keeping the nearest see-through layers it meets (`queryLayers`,
multi-hit traversal after Gribble et al. 2014) against one traversal a layer. Medians in ms, the desk over 3 legs and
the handheld at 1280x800 over 2, each side after a warm-up leg; `trace` and `panes` are the zones' medians.

| place | layers kept | desk frame | desk p99 | desk `trace` | desk `panes` | handheld frame | handheld p99 | handheld `trace` | handheld `panes` |
|---|---|---|---|---|---|---|---|---|---|
| `dubdilla-crystal` | one ray a layer | 6.41 | 7.91 | 0.685 | 0.823 | 78.79 | 80.99 | 9.02 | 16.34 |
| | 2 | 6.28 | 8.06 | 0.570 | 0.791 | 76.60 | 78.86 | 7.54 | 15.67 |
| | 4 | 6.09 | 6.57 | 0.471 | 0.734 | 71.69 | 74.60 | 6.01 | 12.29 |
| | 8 | 6.06 | 6.55 | 0.422 | 0.775 | 69.68 | 71.65 | 5.91 | 10.45 |
| `balmora-mages-guild` | one ray a layer | 5.49 | 7.38 | 0.352 | 0.123 | 55.03 | 58.96 | 4.78 | 1.69 |
| | 2 | 5.43 | 7.28 | 0.345 | 0.116 | 55.36 | 58.29 | 5.04 | 1.77 |
| | 4 | 5.46 | 7.32 | 0.349 | 0.112 | 55.26 | 60.48 | 5.02 | 1.70 |
| | 8 | 5.41 | 7.22 | 0.361 | 0.120 | 55.92 | 61.94 | 5.66 | 1.70 |
| `andrano-tomb` (desk) | one ray a layer | 4.91 | 7.95 | 0.279 | 0.035 | | | | |
| | 4 | 4.67 | 6.46 | 0.285 | 0.034 | | | | |
| | 8 | 4.69 | 6.62 | 0.301 | 0.035 | | | | |

Four gives the crystal back 7.1 ms of the handheld's frame where eight gives 9.1 and two 2.2; eight costs the guild,
a layer a pixel, 0.9 ms of the handheld's trace and four 0.2. On the desk the layers' stage is fastest at four.
Shot at four with the upscaler off against one ray a layer, every view's channel maps are the same, and the one
composed frame that moved, `balmora-relief`, by 2 of 255 on under 0.01% of its pixels, is the denoiser's.

The queue the peel's loop carries through each layer, five slots of a distance and four words, raises what the two
stages hold. On the desk's NVIDIA driver the eye's stage keeps 2688 bytes of shared memory, from 1152, and `panes`
168 registers, from 128. Under RADV for the handheld's chip (Mesa's drm-shim), the eye's stage holds 112 VGPRs, 128
with a relief, from 96, and `panes` 256 in every tuple, from 192 in three of them. The guild's 0.24 ms of the
handheld's trace is that.

## A glow shown at one value whatever the exposure

`SHOWN_WHITE`, the original's one before the curve, is `SUNLIT_WHITE * DAYLIGHT_GAIN * EXPOSURE_DAY` = 3.2020: what a
white card under the full day shows at the day's settled exposure. The exposure runs from `EXPOSURE_DAY` (0.1257) to
`EXPOSURE_MAX` (20.8), 7.4 stops, which a glow held at a scene radiance followed.

Shot with the upscaler off against the tree before it, at a fire by Seyda Neen's dock and a Bitter Coast mushroom, at
noon and at midnight: the noon flame, a faint smear before, shows its flame; the midnight cap, white before, shows its
texture as at noon. Across every view, the dark rooms' lamps, candles and flames come down from the white they were
blown out to (the mages' guild's lanterns, the yurt's lantern, the Akulakhan chamber's brazier), and the local maps,
shown at an exposure of one, move by up to 61 of 255 on their glows. A frame the meter reads its glows in moves whole
with the exposure: Ald-ruhn's noon by up to 18 of 255 over a quarter of it, which shows no difference by eye.
