# The stages' records and stores: six shader changes on three hosts — 2026-11-30

Base `88de75eb3b`. Each change built as a shader set of its own and read by one binary a host (`--shader-source`),
so no side was built twice: one stack of layers for both eyes (`PaneStack`), the trace storing no channel `direct`
stores again, `direct` taking the solid's glow ahead of its gather, one texture point a ground stack, the cone's
four dot products made once (`SurfaceCone`), and the surface normal's code in twelve-bit fields
(`docs/architecture.md`, "The shaders").

## What each moved

RADV for the handheld's chip under the drm-shim (`Pre-Sched VGPRs` → the registers a wave is given, waves a SIMD), and
the handheld at 1280x800, 300 frames a place, one leg a side, base twice (zones repeat to 0.4%). Each candidate alone
against the tree's set; every one shot at five vanilla places with the upscaler off against the base.

| candidate | RADV | handheld, zone ms | pictures |
|---|---|---|---|
| one `PaneStack` for both eyes | `panes` −19 in every tuple; 256 → 192 registers, 4 → 5 waves, in three of six | `panes` 0.452 → 0.405 ship, 1.710 → 1.421 guild, 12.27 → 10.09 crystal (frame 71.77 → 69.83) | the same, 40 frames; no place has a faded arm |
| the trace stores no channel `direct` stores again | none | `trace` 11.16 → 11.04 ship, 5.16 → 4.87 guild, 6.04 → 5.83 crystal | the same |
| `direct` takes the glow ahead of its gather | `direct` with a relief 132 → 126; 144 → 128, 7 → 8 waves | not benched: vanilla runs no relief tuple | the same (vanilla; no relief tuple shot) |
| one texture point a ground stack | `landing` with the maps 112 → 96, 9 → 10 waves; `paint` −2 | no zone moved at the three vanilla places | the same |
| the cone's four dot products made once | `visibility` −1; `landing` −0.8% instructions | not benched alone | the same |
| the normal's code in twelve-bit fields | 35 kernels 1–2% fewer instructions, none more registers | `shadow` −4.3 to −6.4%, each wavelet level −3.5 to −4.0%: 0.25 to 0.30 ms a frame | the same; `g-surface` and `g-pane-surface` hold other bytes |
| all six, benched and not shot | their sum, but `panes` with the maps and a relief, which stands at 195 on a tier of 192 and keeps 256 | frame 85.58 → 85.15 ship, 55.56 → 54.61 guild, 71.77 → 69.15 crystal; p99 92.31 → 92.04, 56.98 → 55.43, 75.22 → 72.42 | not shot together |

The desk at 1920x1080, three legs a side in turn after a warm-up leg, all six together: frame 5.88 → 5.87 ship,
5.26 → 5.24 guild, 5.98 → 5.97 crystal (p99 6.98 → 6.99, 6.43 → 6.36, 7.43 → 7.39). `trace` −4.7% in the guild and
−2.3% at the crystal, `shadow` −2.6 to −3.5%; `panes` +1.2 to +5.2% (0.004 to 0.009 ms) and `temporal` +1.4 to +3.0%
(0.003 to 0.007 ms), each under a hundredth of a millisecond, which the frame does not show; an NVIDIA kernel is
judged by its time (`.notes/PERF.md`, "What the drivers do").

The AMD iGPU under AMD's Windows driver at 1280x720, 200 frames a place, two legs a side in turn, all six together,
each leg's median: frame 63.17 and 63.20 → 62.18 and 63.14 ship, 49.19 and 49.62 → 48.31 and 47.95 guild, 63.26 and
62.68 → 61.31 and 61.50 crystal. `panes` 1.56 → 1.39 in the guild and 8.45 → 7.45 at the crystal, `direct`
9.73 → 9.21 and 11.74 → 11.17 there and flat at the ship, `trace` −2 to −4%, `shadow` −5 to −7%. Its registers:
`panes` without a sea 239–243 → 192 without the maps and 241 to 244 with them, and 256 → 251 with a sea, `direct` with a relief 141 → 128, the water's stage
177 → 161, `unbounced` 89 → 80; `unbounced` with a relief 90 → 95, inside its tier. No kernel holds scratch.

Measured and dropped, not to be tried again without a new reason:

- **The peel's queue in workgroup shared memory** (`LAYERS_KEPT` slots a lane): `panes` a further −17 registers, and
  5 waves in all six tuples, but its 6144 bytes cap RADV at 5 waves a SIMD, and the handheld's `panes` ran 10.36 ms
  at the crystal against the one stack's 10.09. In `visibility` it frees no register (the peak is not where the queue
  rides) and takes its waves from 8–9 to 5.
- **The fog's reprojection coordinate made past its rays**: 77 → 79 registers.
- **`media`'s eye ask made again past its column, its record read again**: 161 either way, one over the tier's edge.

## What landed

Five of the six. **One texture point a ground stack was not kept**: a layer's own transform is a row's field that two
tests hold (`groundSumsItsLayersByTheWeightsItsMasksName`, the ground composite's tiling), no zone moved on the
handheld's vanilla places, and its one tier, the landing's with the maps on RADV, stands unbenched. The stack's
transform as one field of its material, where the material's own texture point would serve every layer, is the
shape that would take it.

The five together were shot only as landed: every view of `views.cfg` with the upscaler off against the base,
no picture of 84 moved, the trace's channels the same but the two that hold a normal's code, and the composed
frame other at two places by the card's arithmetic under the wavelet, as two runs of the base differ at seven. Ten
pairs of `repeat` agree.

As landed, `direct` stores the glow ahead of `solidLightOf` and not only ahead of the gather inside it, and the
kernel ceilings stand at what each driver reports of the five: on the desk's NVIDIA driver `panes` steps from 168
registers to 128 and keeps up to 112 bytes of a lane's local memory with a sea, where it kept 80; under RADV for the
handheld's chip `panes` holds 192 registers without the maps and `direct` 128 with a relief
(`RtxVisibilityKernelsTest`).

As landed on the two AMD hosts, a leg at the ship, the guild and the crystal each as above, the frame's median:
the handheld 85.27, 54.61 and 69.17 ms against 85.58, 55.56 and 71.77 before, its `panes` 0.406, 1.433 and
10.16 ms; the AMD iGPU under Windows 62.50, 47.81 and 61.17 ms against 63.2, 49.4 and 63.0. The handheld's own Mesa reports the registers the
shim does. AMD's Windows driver holds `direct` at 128 registers with the maps and 112 without, the water's stage
at 161, and `panes` at 192 where the frame has neither a sea nor the maps, 241 to 244 with the maps and no sea,
and 251 to 256 where it has a sea.
