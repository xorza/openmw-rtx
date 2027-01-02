# What a resolve holds by the order it reads in — 2026-12-03

Three orders of `resolve` and `layerWeightOf` changed, each computing what it computed: master `178dfed25c` against
the three together. Every picture of `shot --views=all --map --upscaler=off` is the same on vanilla, the PBR stack
and the Fullrest Repack, 131, 131 and 134 pictures.

## The three

- **A layer's eye in its relief's frame, made ahead of its sheet's point** (`layerWeightOf`): the peel's weigh of a
  layer made the layer's texture point, then its relief's frame, then shifted the point. The frame reads the
  cone's two gradients and the hit's normal, which stood through the point's own arithmetic, where the eye's stage
  peaks; made first, three numbers stand in their place.
- **A hit's colours interpolated ahead of the rows read past the stack** (`resolve`): the material's row was read
  again, whole, and then the three corners' colours fetched and mixed, so seventeen of the row's words stood
  through the mix. The colours first, and the row's words are loaded where the tints take them.
- **The dark map taken to the lobe and the opacity where it is read** (`resolve`): its four numbers stood
  through a mod's laid maps, whose reads make a second point, for two multiplies past them.

## Registers

RADV for the handheld's chip under Mesa's drm-shim, before scheduling → the registers a wave is given, and AMD's
Windows driver on an AMD integrated GPU, `numUsedVgprs`. A kernel not named holds what it held.

| kernel | RADV, the eye's order | RADV, all three | AMD's Windows driver, all three |
|---|---|---|---|
| `visibility maps relief` | 111 → 110, 128 → 112, 8 → 9 waves | the same | 128 |
| `visibility sea maps relief` | 112 → 111, 128 → 112, 8 → 9 waves | the same | 128 |
| `direct`, `direct sea` | — | 95 → 93, 96 | 126, 112 |
| `landing`, `landing sea` | — | 89 → 88, 96 | 96, 112 |
| `landing maps relief` | — | 96 → 95, 112 | 109 → 96 |
| `landing sea maps relief` | — | 96 → 95, 112 | 125 → 112 |
| `panes maps` | — | 197, 256 | 233 → 192 |
| `panes maps relief` | — | 191, 192 | 234 → 192 |

- **On AMD's Windows driver the colours' order alone** takes `landing sea maps relief` to 112 and both `panes`
  kernels to 192, and puts `paint sea` at 96 from 94; with the dark map's order `landing maps relief` stands at 96
  and `paint sea` at 94 again. The eye's order moves no kernel there.
- **On NVIDIA's** `direct maps relief` holds 126 registers from 128, `direct sea maps relief` 127, and `paint sea
  maps relief` no shared memory from 384 bytes.
- **RADV's landing with a relief stands at 95 before scheduling and is still given 112**, where `direct` at 95
  was given 96: what a wave is given is the scheduler's, a register or two past the demand.

## Time

Frame and zone medians in ms, the default suite, each side a shader set of one binary (`--shaders`), the sides turn
about after a warm-up leg. The handheld at 1280x800, 300 frames a place, its clock held, two legs a side; the AMD
integrated GPU at 1280x720, 200 frames, two legs a side; a high-end NVIDIA laptop GPU at 1920x1080, three legs a
side.

| content | machine | seyda-neen-ship | seyda-neen-ship-dawn | balmora-mages-guild |
|---|---|---|---|---|
| vanilla | handheld | 82.99 → 82.97 | 98.36 → 98.46 | 53.00 → 53.00 |
| vanilla | AMD integrated | 54.24 → 54.22 | 62.26 → 62.41 | 41.35 → 41.06 |
| PBR | handheld | 96.37 → 95.56 (−0.8%) | 114.27 → 113.52 (−0.7%) | 64.53 → 64.18 (−0.5%) |
| PBR | AMD integrated | 61.10 → 60.75 (−0.6%) | 70.89 → 70.07 (−1.2%) | 47.47 → 46.78 (−1.4%) |
| Repack | handheld | 105.67 → 105.59 | 121.08 → 120.97 | 71.21 → 71.15 |
| Repack | AMD integrated | 67.85 → 66.77 (−1.6%) | 79.47 → 78.75 (−0.9%) | 55.48 → 54.64 (−1.5%) |

- **The handheld's `trace` with a relief**: 11.375 → 10.567 at the ship, 11.484 → 10.664 at dawn and 5.040 →
  4.732 in the guild, 6.1 to 7.1%, the eye's stage at nine waves for eight.
- **The AMD integrated GPU's `landing`** with the PBR stack 9.593 → 9.148, 11.683 → 11.099 and 7.968 → 7.505,
  and with the Repack 11.363 → 10.782, 13.936 → 13.184 and 10.894 → 10.201, 4.6 to 6.4%; its `panes` in the PBR
  guild 1.533 → 1.329.
- **What rose**: the handheld's `direct` by 0.02 to 0.04 ms on vanilla, 0.2%, past the spread of its legs
  (0.007 to 0.015), and the AMD integrated GPU's by 0.05 ms outdoors on the PBR stack, 0.3 to 0.5%, where its
  guild's fell by 1.2%. No frame row rose past its spread.
- **The NVIDIA GPU**: every row within the spread of its legs on the three contents, with the solid's class named
  where its hit is stored as well (`2026-12-03-frame-memory-traffic.md`), but `trace` in the two mapped guilds,
  0.342 → 0.334 and 0.424 → 0.415, and `direct` in the Repack's guild, 0.749 → 0.755. Its `direct` at dawn stands
  at one of two medians a leg, 0.76 or 0.81, on both sides: seven legs a side met the lower five times and three.

**A Windows machine's own profile named the PBR stack**: its vanilla legs read a profile made for them beside the
runs, Morrowind's data folder alone under the same three content files.

## Tried and taken back

- **The queue's last slot cleared as a turn takes its nearest layer** (`nextLayer`): the compiler held it constant
  already; no kernel's registers moved.
- **A stack's own sheet's point made again past its layers**, which wears no map of its own sheet's: the point is
  not what rides the layers' loop. `bounce maps relief` 100 → 103 before scheduling and `direct maps relief` 126 →
  127 on RADV, no kernel fewer.
