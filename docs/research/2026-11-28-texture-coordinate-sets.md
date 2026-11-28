# Texture coordinate sets and each unit's transform — 2026-11-28

Prompted by a report on PR 72 of Glow in the Dahrk's windows sliding: the light behind a window scrolled with the
frame around it.

## What upstream draws

- **`NifOsg` binds every texture unit an array of its own** (`nifloader.cpp`), a copy of the NIF's UV set that unit's
  map names, so two units on one UV set hold equal arrays and two UV sets with equal coordinates do too.
- **A `UVController` moves the units whose map reads its own UV set** and no other, writing `texMat<unit>`
  (`controller.cpp`); `objects.vert` reads each map's coordinates through its own unit's matrix. A transform is a
  unit's, and a set's only through the units that read it.

## The content

Every NIF shape scanned for the UV sets its texturing property's maps read and the sets its `UVController`s move:

| Content | Shapes | Reading two sets or more | Three or more | Animated | Animated, two sets or more | Animation on a set the base does not read |
|---|---|---|---|---|---|---|
| Morrowind, Tribunal, Bloodmoon | 42537 | 28 | 0 | 116 | 0 | 0 |
| Glow in the Dahrk 3.3 | 2457 | 94 | 61 | 352 | 82 | 0 |
| Morrowind Fullrest Repack | 228921 | 1697 | 226 | 905 | 344 | 73 |

No shape binds a map past the sixth unit, and none reads more than four sets. A window of Glow in the Dahrk reads its
frame and its light off three sets and scrolls only the light's.

## What it was drawn as

The trace read a mesh's first set and one set past it, and every map through the diffuse's transform: a third set
was read as the first, through the scroll, so the frame slid with the light; and a map that the content scrolls on a
set the base does not read stood still.

## What it costs a kernel

Every set a unit binds is read, up to three past the first, and each map through its own unit's transform; a mesh
that binds a fifth set is refused. Measured with the kernel ceilings' test on the desk's NVIDIA card and under RADV's
drm-shim for the handheld's chip and the Windows machine's:

- **The kernels without the maps hold what they held**, on every driver: a dark map's and a glow's unit say in the
  material's row whether they read apart from the diffuse's point, so a hit on the first set reads no further row.
- **The landing with the maps**, which stood at its ceiling, goes over on both: on NVIDIA from 896 bytes of shared
  memory to 1152 at the same 96 registers, and under RADV from 96 registers to 112 for both chips. Under RADV a set's
  place in the address alone takes it over: the committed reader's address, which no set moved, held 96 with
  everything else in place.
- **The sets laid set after set** and not vertex by vertex: a stride of the set count multiplied every corner, which
  took `direct` and the bounce with the maps a step over under RADV as well.
- **One path to either set's block**, chosen without a jump: a branch to the first set beside the others took the
  landing with the maps on NVIDIA from 96 registers to 114.
- **No transform read ahead of the choice of point**: carrying the diffuse's transform into each map's read, or the
  row of transforms read ahead of the choice, took the bounce and the landing with the maps over on NVIDIA by up to
  24 registers.

On the hardware, against the committed reader, every pipeline compiled for `seyda-neen-ship` at 960x540
(`bench --frames=1 --pipeline-code`):

- **The handheld under its RADV**: the landing with the maps and a relief from 96 registers to 112, both seas, as the
  drm-shim said; every other kernel at its count, and none holding scratch. The trace's kernels grew by 200 to 550
  instructions, 3 to 6%.
- **The Windows machine's AMD integrated GPU under AMD's driver**: no kernel past its ceiling and none holding
  scratch. The landing with the maps and a relief from 109 registers to 110, `unbounced` from 84 to 89, and the trace's
  kernels by 170 to 440 instructions, 1 to 5%.
- **The pictures**: every vanilla place the same; on the Repack, `balmora-fog-night` and `balmora-storm-night` moved,
  on 0.15 and 0.17% of their pixels, where a window's glass now shows the pattern its own set lays in place of a
  smooth slab.

## What it costs a frame

The committed reader (`4819ff3794`) against this change, the default suite, a throwaway leg a side and then the sides
in turn; frame medians and the landing's, medians of the legs' medians:

- **The desk** (`bench --window=false`, 1920x1080, three legs a side): no frame median moved past its legs' spread on
  vanilla, the PBR stack or the Repack, the landing within 0.8% everywhere.
- **The Windows machine's AMD integrated GPU** (`--size=1280x720 --frames=200`, two legs a side): every frame median
  within 0.3% on vanilla and the Repack, the landing within 0.5%. Its PBR profile names a stack the machine no longer
  holds, so it ran none.
- **The handheld** (`--size=1280x800 --frames=300`, two legs a side): vanilla within 0.3%. With the maps the landing,
  a register step over, takes 6 to 7.5% more, and the frame 0.6 to 1.6% more:

| content | place | frame | landing |
|---|---|---|---|
| PBR | ship | 94.41 → 95.00 ms (+0.6%) | 13.33 → 14.13 ms (+5.9%) |
| PBR | ship at dawn | 111.69 → 112.48 ms (+0.7%) | 15.87 → 16.90 ms (+6.5%) |
| PBR | guild | 64.76 → 65.47 ms (+1.1%) | 10.89 → 11.69 ms (+7.3%) |
| Repack | ship | 103.86 → 104.58 ms (+0.7%) | 15.04 → 16.06 ms (+6.7%) |
| Repack | ship at dawn | 118.25 → 119.33 ms (+0.9%) | 18.59 → 19.97 ms (+7.5%) |
| Repack | guild | 70.56 → 71.66 ms (+1.6%) | 14.61 → 15.68 ms (+7.3%) |
