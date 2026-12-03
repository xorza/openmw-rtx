# What a frame reads of the card's memory, and what a read back costs — 2026-12-03

Where a frame's memory traffic is, measured on the handheld (an AMD APU under RADV) by the driver's own counters,
`bench --counters --size=1280x800 --frames=120`, traced at 853x533 under FSR; and which of the frame's images each
kernel loads and stores, read off the modules with their names (`shaders-source`, `OpImageRead` and `OpImageWrite`
by variable). The counters' run stands at the kernel's profiling clock, so its times are not the frame's; its bytes
are. The pass read fifteen of the driver's seventeen counters: what a zone wrote and its second-level cache's hits
were left out. `direct`'s row and the sums are a second run's the same day, after its zone became one query a frame
(`docs/architecture.md`, "Stages that share a zone open it once"); no other zone's reads moved by more than 2 MB.

## What a frame reads

`VRAM read size` a zone, MB a frame, the median of a run; the largest first at the ship.

| zone | vanilla ship | dawn | guild | PBR ship | dawn | guild | Repack ship | dawn | guild |
|---|---|---|---|---|---|---|---|---|---|
| every zone counted | 1221 | 1451 | 561 | 1471 | 1770 | 760 | 1434 | 1678 | 887 |
| `landing` | 311 | 346 | 117 | 381 | 441 | 153 | 384 | 442 | 296 |
| `bounce` | 276 | 275 | 68 | 354 | 352 | 125 | 328 | 312 | 140 |
| `air` | 156 | 274 | 13 | 166 | 295 | 15 | 169 | 291 | 28 |
| `direct` | 74 | 155 | 62 | 130 | 244 | 126 | 91 | 208 | 98 |
| `tlas` | 62 | 62 | 5 | 65 | 65 | 6 | 37 | 37 | — |
| `temporal` | 56 | 56 | 53 | 73 | 73 | 74 | 65 | 65 | 61 |
| `filter3` | 55 | 55 | 49 | 63 | 63 | 57 | 62 | 62 | 57 |
| `upscale` | 53 | 53 | 53 | 53 | 53 | 53 | 53 | 53 | 53 |
| `clamp` | 36 | 37 | 37 | 43 | 45 | 46 | 40 | 40 | 38 |
| `shadow` | 18 | 20 | 16 | 18 | 20 | 16 | 20 | 21 | 16 |
| `filter0`, `filter1`, `filter2` | 13, 11, 11 | the same | 14, 11, 11 | 14, 11, 11 | the same | the same | 14, 11, 11 | the same | the same |
| `trace` | 11 | 11 | — | 13 | 12 | — | 41 | 17 | 9 |

- **The first run read the lamp lists' dispatch as `direct`'s**, 7169 waves of a hundred instructions each at the
  ship and 3.7 MB: the paint, the direct light and the lamp lists each opened the zone, and of three queries a
  frame the median is the middle one, a wave and an image load a tile of the lists' 107 by 67.
- **Three zones read three fifths of an outdoor frame, and none of them is the eye's**: the landing, the bounce
  and the air's froxels, whose rays leave from points that share nothing with their neighbours'. Their first-level
  cache answers half their loads (49 to 63%) where the eye's stage is answered nine in ten (89%).
- **The direct light reads 74 to 130 MB at the ship and twice that at dawn**, 155 to 244: 6 to 8 MB a millisecond
  of the counters' frame, its first-level cache answering four loads in five by day (73 to 82%) and two in three at
  dawn (64 to 70%).
- **The eye's stage reads 11 MB of the 1221**, 0.8 MB a millisecond where the landing reads 24: what bounds it is
  its waves, and what bounds the landing is what it reads.
- **The air's rays at dawn read as much as the bounce's**, 274 to 295 MB, 15.6 to 17.3 ms of the counters' frame:
  the moons' rays beside the sun's.
- **The denoisers and the upscaler read 244 to 290 MB wherever the frame is**, a fifth of an outdoor frame and
  three to four tenths of a room's. The wavelet's last level reads five times what its second and third do, since it composes the frame
  and reads the thirteen channels the composite does (`atrouscompose.comp`).
- **The top level's build reads 62 MB**, 4 ms, each frame something moves.

## What a kernel reads and writes of the frame's images

Bytes a pixel by the formats `gbuffer.h` names, each image a kernel touches counted once, whichever of its paths
reads it: the most one pixel can ask.

| kernel | loads | stores |
|---|---|---|
| `visibility` | 68 | 192 |
| `direct` | 128 | 118 |
| `bounce`, a ray | 160 | 156 |
| `landing`, a ray | 168 | 24 |
| `unbounced` | 120 | 12 |
| `panes`, `media`, `paint` | 68, 28, 64 | 60, 16, 16 |
| `composite`, or the wavelet's last level | 114 | 2 and the frame |

A pixel's hit and its ray are three images, 48 bytes, which `direct`, each bounce ray and the paint read; the
record is 16, read by every stage and stored by three; what the path let through 16, read by four. A solid pixel
of a vanilla frame with one bounce ray comes to some 330 bytes loaded and 320 stored over the trace's stages.

## What a read back costs

The eye's stage named the class of the solid it ended on by reading the record and the hit it had just stored
(`storedSolidClassOf`), two loads a pixel. Named where it stores the hit (`solidClassOf`), a pixel traced there
loads neither; the water's stage still reads them for the pixels it does not trace. No kernel's registers moved on
RADV, and `shot`'s pictures are the same on the three contents.

`trace`, ms, the default suite, a shader set a side of one binary, two legs a side turn about (three on the NVIDIA
GPU, where the other side is master's set):

| machine | content | ship | dawn | guild |
|---|---|---|---|---|
| handheld | vanilla | 10.678 → 10.430 | 10.787 → 10.545 | 4.636 → 4.412 |
| handheld | PBR | 10.564 → 10.311 | 10.663 → 10.412 | 4.733 → 4.490 |
| AMD integrated | vanilla | 5.460 → 5.354 | 5.586 → 5.488 | 3.229 → 3.108 |
| AMD integrated | PBR | 5.420 → 5.326 | 5.456 → 5.369 | 3.350 → 3.215 |
| NVIDIA | PBR, Repack | within the spread | within the spread | 0.342 → 0.334, 0.424 → 0.415 |

2.2 to 5.1% of the zone on the handheld and 1.6 to 4.0% on the AMD integrated GPU, 0.2 to 0.4% of the handheld's
frame. **A quarter of a millisecond for 15 MB of loads**, two texels of 16 bytes a pixel at this extent: 60 MB a
millisecond, the order of what the frame's busiest readers move (the wavelet's last level 38, the landing 24), so
a load a pixel taken out of a stage is worth its bytes at about that rate.

## Tried and taken back

- **The eye's own solid's surface channel left to the direct stage**, which holds its distance, a store and a load
  of every such pixel fewer: `direct` 95 → 94 registers before scheduling on RADV and given 112 for 96, nine waves
  for ten, on vanilla.

## What is left, by what it would cost

- **The deliberate reads back**: the bounce's stage loads its record three times and the landing what the bounce
  handed it twice, each so that a traversal holds less (`2026-11-15-radv-wave-tiers.md`). Each is a load of the
  kind above and a register tier's risk to take out.
- **The air's rays**: the one zone of the three whose rays a frame could share with the next, a look's decision.
- **Narrower formats** (the path's throughput and the two ray images in halves): pictures move, and
  `docs/architecture.md` holds exact numbers over smaller ones.
