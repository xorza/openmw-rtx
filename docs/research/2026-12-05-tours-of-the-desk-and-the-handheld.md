# Tours of the desk and the handheld — 2026-12-05

Every content's whole tour on the desk and the handheld, flown twice: a first flight at `f133828537`, over the stores
that commit left after it retired the layout before, and a second at `86a81ded5a`, over the stores the first flight
left. Against `2026-12-04-three-machines-again.md` at `a7dd0f5659`. The AMD iGPU's flights came in after and stand in
a section of their own at the end, flown in a Remote Desktop session and held against nothing. No tour met a fault,
and the Repack's four refusals are the expected ones.

**A place's counts are now the difference from the place before** (`f133828537`), so they hold the arrival at a
place as well as its measured frames: the uploads, the reads and the copies below are not the earlier notes' counts,
which held the measured frames alone.

## Tours

`./omw release tour --every=1`, 800x600 from 470x352 traced. The median over a kind's legs of a leg's median and of
its p99, and the tour's worst frame, ms.

| machine | content | flight | land | rooms | worst | measured, s |
|---|---|---|---|---|---|---|
| desk | vanilla | second | 1.95, 13.62 | 1.19, 1.66 | 37.2 | 77 |
| desk | PBR | second | 2.26, 15.49 | 1.35, 1.96 | 34.3 | 89 |
| desk | Repack | second | 4.12, 30.51 | 2.10, 2.81 | 273.9 | 544 |
| handheld | vanilla | second | 24.20, 79.43 | 13.85, 18.06 | 152.1 | 838 |
| handheld | PBR | second | 28.08, 90.78 | 16.54, 21.18 | 182.3 | 964 |
| handheld | Repack | second | 27.32, 94.97 | 15.86, 21.62 | 549.8 | 2745 |
| desk | vanilla | first | 2.06, 258.81 | 1.17, 1.72 | 367.3 | 201 |
| desk | PBR | first | 2.24, 18.71 | 1.34, 2.03 | 129.1 | 93 |
| desk | Repack | first | 4.10, 215.70 | 2.04, 2.94 | 971.4 | 847 |
| handheld | vanilla | first | 25.32, 107.42 | 13.91, 17.55 | 363.9 | 886 |
| handheld | PBR | first | 28.49, 90.39 | 16.57, 20.39 | 175.1 | 970 |
| handheld | Repack | first | 27.76, 131.04 | 16.41, 21.96 | 1324.3 | 2896 |

- **The second flights stand where the last note's stood but the desk's Repack on land**: 4.12 ms against 3.78, 9%
  over, and 4.24 at `f133828537`; its vanilla 1.95 against 1.93 and its PBR 2.26 against 2.25, and the handheld's
  three medians within 1%. The frame thread runs 31.4 million instructions a frame there at 1.24 a cycle. What
  moved it was not looked for.
- **The store's take-over moved no frame**: the desk flew the second flight at both commits, the land's medians 1.95,
  2.21 and 4.24 ms at `f133828537` against 1.95, 2.26 and 4.12.
- **A first flight's long frames are the navigator's tiles made under the loading screen**, `interface` leading 453
  of the desk's vanilla flight's and 691 of its Repack's; a second flight has none on the desk and one on the
  handheld.

## What leads a long frame

A second flight's frames over three of their leg's medians, by the row that leads them, and the worst of each, ms.

| machine | content | `update` | `finish` | others |
|---|---|---|---|---|
| desk | vanilla | 106, 37 | none | none |
| desk | PBR | 169, 34 | none | none |
| desk | Repack | 1497, 274 | none | none |
| handheld | vanilla | 590, 144 | 663, 152 | none |
| handheld | PBR | 576, 180 | 719, 182 | `place` 6, 67 |
| handheld | Repack | 1911, 371 | 2212, 103 | `walk` 2, 49 |

- **The handheld's `finish` frames are the card's**: the frame thread waiting on the frame before. The ones a tour
  lists run 23 ms at the median after a frame of 14 on vanilla, 48 after 18 on the Repack; none is a change of cells,
  and 3 of vanilla's 40 and 15 of the Repack's 71 follow meshes arriving.
- **The worst frame of the handheld's vanilla and PBR flights is the sprites' composite**: one frame of the second
  leg, `22,-12`, where `puffs` takes 87.6 and 97.5 ms against a median of 0.55 and 0.57, with `trace` 21 and 27 ms
  over its own. The desk's same leg holds one of 4.5 ms against a median of 0.04, on both contents.

## The handheld's card

A second flight's zones on land, a leg's median, ms, over the legs a zone ran on.

| content | `puffs` | `trace` | `tlas` | `direct` | `air` | `bounce` | `waves` | `upscale` |
|---|---|---|---|---|---|---|---|---|
| vanilla | 3.24 | 2.77 | 2.17 | 2.05 | 1.99 | 1.74 | 1.54 | 1.27 |
| PBR | 3.44 | 3.21 | 2.41 | 3.11 | 2.04 | 2.64 | 1.54 | 1.27 |
| Repack | 2.64 | 3.66 | 1.63 | 2.36 | 2.40 | 2.51 | 1.56 | 1.28 |

- **`puffs` under a weather that falls is the largest zone there is**: 4.9 ms a leg's median under snow and 5.8
  under an ash storm on vanilla, their p99 8.2 and 14.6; 7.0 under the Repack's blight, p99 20.3.
- **`waves` runs on every leg of a cell with water**: all 18 land legs of vanilla and all 55 of the Repack, and 27 of
  vanilla's 74 rooms and 40 of the Repack's 99, at 1.52 to 1.56 ms, 6% of a land frame and 11% of those rooms' 14.0.
  The desk's is 0.06 ms.
- **The frame thread runs half an instruction a cycle**: 15.2 and 29.4 million instructions a frame on vanilla's and
  the Repack's land at 0.49 and 0.50 a cycle, against the desk's 15.3 and 31.4 million at 1.47 and 1.24.

## What a frame writes of a scene that stands

A second flight's `upload` row and the bytes it staged, a leg's median.

| machine | content | kind | instances | buffers a frame, KiB | `upload`, ms | `tlas`, ms |
|---|---|---|---|---|---|---|
| desk | vanilla | land | 10190 | 540 | 0.51 | 0.28 |
| desk | vanilla | rooms | 1018 | 88 | 0.15 | 0.03 |
| desk | Repack | land | 12985 | 615 | 0.68 | 0.26 |
| desk | Repack | rooms | 1817 | 112 | 0.22 | 0.05 |
| handheld | vanilla | land | 10184 | 541 | 1.80 | 2.17 |
| handheld | vanilla | rooms | 1018 | 89 | 0.82 | 0.40 |

The row is 26% of the desk's vanilla land frame, and `tlas` its largest zone there.

## Uploads and reads over a second flight

MiB; `again` is `ResidencyReport::mBytesUploadedAgain`.

| machine | content | uploaded | of it again | copied | texel reads, their bytes | read from storage | the arena at most | its cap at the least |
|---|---|---|---|---|---|---|---|---|
| desk | vanilla | 99 | 0 | 1 | 5552, 134 | 39 | 448 | 12944 |
| desk | PBR | 10741 | 0 | 732 | 5674, 5202 | 6522 | 8448 | 12878 |
| desk | Repack | 11844 | 0 | 363 | 47268, 18549 | 1260 | 2117 | 12421 |
| handheld | vanilla | 125 | 0 | 90 | 5566, 135 | 1089 | 1280 | 5126 |
| handheld | PBR | 23163 | 4351, 19% | 11050 | 11068, 10430 | 16041 | 5120 | 5062 |
| handheld | Repack | 12075 | 0 | 507 | 46266, 18336 | 16211 | 3525 | 3429 |

- **What arrives late in view**, frames of a second flight: a texture drawn as its stand-in on 130, 249 and 2,143 of
  the desk's and 146, 726 and 3,279 of the handheld's, 13, 39 and 40 textures at the most; a placement drawn before
  its mesh stood on 7, 18 and 60 of the desk's and 25, 141 and 120 of the handheld's, 24 in a leg at the most.
- **The handheld's Repack flight ends with 6.5 GiB anonymous and 1.9 GiB swapped out**, 0.6 GiB of it read back in
  and 7.7 s stalled on memory over the flight; the desk's ends at 8.5 GiB.

## The stores

- **No second flight missed or refused an entry.** The preparation walked every source once at `86a81ded5a`, its
  signature being another's, and made nothing: 0.46 s on the desk's PBR, 2.9 s on its Repack, 5.0 s on the
  handheld's vanilla and 74.6 s on its Repack, 63.4 s of CPU.
- **Every flight adds to the navigator's tiles**, which stand in a store of their own with no cap. Tiles asked, read
  from the store and handed to it:

  | machine | content | flight | asked | read | handed |
  |---|---|---|---|---|---|
  | desk | vanilla | first | 55819 | 1569 | 40751 |
  | desk | vanilla | second | 108404 | 75386 | 7579 |
  | desk | Repack | first | 197215 | 3208 | 149737 |
  | desk | Repack | second | 343733 | 219854 | 58110 |
  | handheld | vanilla | second | 178006 | 104939 | 29238 |
  | handheld | Repack | second | 446267 | 224233 | 131140 |

  The desk's store held 366,496 tiles in 1.5 GiB after three flights of each content, which handed it 361,140, and
  the handheld's 482,006 in 2.0 GiB after two, which handed it 478,900: a tile handed over is a file that was not
  there. A tile is 1.6 KiB at the median and takes a block of 4. Three second flights add 73,943 tiles on the desk
  and 177,551 on the handheld, 0.3 and 0.75 GiB. What they are is in
  `2026-12-05-the-navigators-tiles-over-eight-flights.md`: a flight reaching tiles the ones before it did not.

## The AMD iGPU's flights

A first flight of each content at `f133828537` and a second over the stores it left, at `538f549e0b`, `9065e1b2a2` and
`09532d52b1`, whose renderer is `86a81ded5a`'s. Its gate and `./omw release test` ended clean at `f133828537`.

| content | flight | land | rooms | worst | measured, s |
|---|---|---|---|---|---|
| vanilla | second | 27.34, 82.89 | 16.41, 23.81 | 141.5 | 973 |
| PBR | second | 31.25, 90.33 | 18.69, 25.16 | 195.2 | 1096 |
| Repack | second | 34.45, 109.74 | 21.59, 31.61 | 779.1 | 3670 |
| vanilla | first | 27.68, 449.46 | 16.51, 23.72 | 608.0 | 1178 |
| PBR | first | 31.69, 96.52 | 18.63, 25.78 | 258.3 | 1114 |
| Repack | first | 35.51, 368.93 | 21.78, 31.61 | 1320.4 | 4115 |

- **No flight met a fault**, the Repack's four refusals the expected ones, and no second flight missed or refused a
  store entry.
- **Every flight ran in a Remote Desktop session, and its frame times are held against no other note's**: the
  machine was started again between the last note's flights and these, and the session the tours ran in was a
  remote one, whose service had used 11,263 s of processor time in the 10.4 hours since. The last note's session is
  not recorded. Against it the land's medians stand 12, 15 and 5% over and the rooms' 24, 20 and 43%, where the
  desk's and the handheld's stand within 1% over the same commits.
- **What moved is the frame thread, not the card**: a vanilla room's zones sum to 14.7 ms against 13.9, and its
  frame went from waiting on the card to never waiting. A leg's median, ms:

  | vanilla | walk | update | upload | trace | present | finish |
  |---|---|---|---|---|---|---|
  | rooms at `a7dd0f5659` | 0.62 | 2.85 | 0.48 | 0.22 | 1.24 | 6.02 |
  | rooms, second flight | 4.34 | 5.14 | 2.25 | 1.06 | 1.71 | 0.24 |
  | land at `a7dd0f5659` | 4.90 | 3.36 | 4.01 | 0.61 | 0.94 | 0.28 |
  | land, second flight | 5.82 | 4.53 | 7.11 | 1.42 | 2.29 | 0.28 |

  The first and second flights agree row for row, six hours apart. Whether a console session flies the last note's
  figures was not measured.
- **Uploads and reads over a second flight**, MiB: 90, 9,837 and 11,807 uploaded, none of it again, 12, 877 and 585
  copied; 5,551, 5,700 and 47,131 texel reads of 133, 5,219 and 18,532; the arena 768, 8,108 and 2,693 at the most
  under a cap of 10,546, 10,418 and 9,903 at the least. The process ends at 1.8, 7.7 and 9.4 GiB anonymous, nothing
  swapped out.
- **The navigator's tiles read and handed over**: 1,210 and 41,083, 40,758 and 12,246, 4,579 and 155,132 on the
  first flights; 54,935 and 10,327, 66,223 and 10,624, 161,410 and 78,520 on the second.

