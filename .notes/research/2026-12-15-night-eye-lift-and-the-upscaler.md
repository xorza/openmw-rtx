# Night-Eye's lift and the upscaler — 2026-12-15

Issue 106: at a high magnitude, Night-Eye shows the upscaler's jitter. The lift was a channel of display values the tone
pass added after the curve, behind the upscaler, read at the traced pixel under each shown pixel with the jitter taken
back off. Nothing put it together across frames, so each frame showed one jittered sample of every edge it crossed.
Measured at `44990e841b` on a high-end NVIDIA laptop GPU, release, `./omw release noise --views=andrano-tomb
--upscaler=dlss --night-eye=<n>` (the harness holds the magnitude to 100).

## The jitter, before

| Night-Eye | frame noise mean | p99 | worst tile | bias | fireflies in a thousand |
|---|---|---|---|---|---|
| 0 | 0.69 | 1.72 | 1.08 | 0.90 | 0.03 |
| 100 | 1.37 | 6.06 | 3.23 | 1.33 | 0.11 |

A frame against the mean of 16 frames, in display values: an absolute difference of mean 0.52 and p99 1.7 without the
lift, 1.04 and 5.3 with it. Without the lift the difference is soft noise; with it the difference draws the scene's
edges and the textures' structure, which is the jitter and not the trace's noise.

## The lift as light before the upscaler, after

The lift written by the trace as radiance, `ambient albedo × 0.7·magnitude/100 × SHOWN_WHITE / exposure`, added by the
composite, reconstructed with the rest, and taken back off by the meter.

| Night-Eye | frame noise mean | p99 | worst tile | bias | fireflies in a thousand |
|---|---|---|---|---|---|
| 0 | 0.69 | 1.72 | 1.08 | 0.90 | 0.03 |
| 100 | 0.76 | 2.12 | 1.00 | 0.76 | 0.00 |

Without Night-Eye every number is the same as before. The channel is now a radiance channel at the run's width rather
than four bytes a pixel: the frame's memory rose by 31.3 MiB at this place's extent.

## Under FSR on AMD, after

The same place and legs with `--upscaler=fsr`, upscaled from 1280×720 to 1920×1080: on a handheld AMD APU under
Mesa's RADV, the desk's release build of the change; on a low-end AMD integrated GPU under Windows, the change built
there. `check` passed its 59 checks on both.

| machine | Night-Eye | frame noise mean | p99 | worst tile | fireflies in a thousand |
|---|---|---|---|---|---|
| handheld | 0 | 0.72 | 2.06 | 1.07 | 0.53 |
| handheld | 100 | 0.71 | 1.91 | 1.02 | 0.00 |
| integrated, Windows | 0 | 0.93 | 3.66 | 1.35 | 0.29 |
| integrated, Windows | 100 | 0.74 | 2.22 | 1.01 | 0.00 |

## What it costs

`bench --size=960x540` on the Windows integrated GPU, the default suite, each side after a warm-up run of its own:
the change twice and its base once between them, medians in ms. The two runs of the change agree to 0.01 ms in every
zone below. The reads are paid with Night-Eye off as well: the composer and the meter read the channel every frame.

| zone | seyda-neen-ship | seyda-neen-ship-dawn | balmora-mages-guild |
|---|---|---|---|
| composing level (`filter3`) | +0.050 | +0.050 | +0.046 |
| exposure | +0.044 | +0.044 | +0.049 |
| direct | +0.036 | +0.067 | +0.017 |
| bounce, the split pixels' lift no longer blended there | −0.110 | −0.107 | +0.012 |
| every GPU zone | +0.012 | +0.065 | +0.120 |

## Why not after the curve at all

NVIDIA's DLSS programming guide places the upscaler at the start of post-processing and asks for everything that is
part of the scene to reach it; a layer added after it is the HUD's place, drawn at the display's pixels. A lift drawn
at the traced pixels is neither.
