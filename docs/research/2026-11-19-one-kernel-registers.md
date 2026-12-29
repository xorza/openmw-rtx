# What one kernel a stage would hold, against the tuples — 2026-11-19

Which of a frame's facts earn a kernel of their own. Every trace kernel of every tuple, compiled for the handheld's chip
(RDNA 2) by RADV under Mesa's `amdgpu` drm-shim (`2026-11-15-radv-wave-tiers.md` says how), at `5af8ad5b96` unless a
section names another commit. Registers are the highest VGPR the final code names, plus one; a 32-lane tier is sixteen
of them, and 80, 96, 112 and 128 run 12, 10, 9 and 8 waves. Times are `bench --window=false --size=960x540`, the two
sides interleaved twice after a throwaway leg.

## A stage's registers by the scene it draws

RADV, and AMD's Windows driver on an integrated RDNA 2 GPU after the stroke:

| stage | room | day exterior | normal maps | maps and a relief | a dark map's alpha | one kernel for all |
|---|---|---|---|---|---|---|
| visibility | 96 / 96 | 96 / 110 | 128 / 128 | 128 / 128 | 96 / 109 | 128 / 128 |
| water | — | 144 / 161 | 160 / 177 | 144 / 177 | 160 / 190 | 160 / 190 |
| direct | 96 / 109 | 96 / 112 | 112 / 125 | 128 / 128 | 112 / 125 | 128 / 128 |
| panes | 192 / 192 | 192 / 250 | 192 / 255 | 192 / 255 | 192 / 256 | 253 / 255 |
| landing | 96 / 96 | 96 / 112 | 112 / 112 | 112 / 112 | 112 / 112 | 128 / 128 |
| bounce | 80 / 96 | 80 / 96 | 112 / 112 | 112 / 112 | 96 / 96 | 112 / 125 |
| unbounced | 80 / 88 | 80 / 96 | 80 / 96 | 80 / 96 | 80 / 96 | 80 / 96 |

- **The normal and specular maps**: 32 registers in the eye's stage on RADV, 16 to 32 in the bounce and the landing, up
  to 16 in the rest.
- **A dark map's alpha**: 16 in every stage that reads it inside a traversal's candidate test.
- **A relief**: 16 in `direct`.
- **The sun, the moons, the sea and a mod's maps**: none on RADV in a scene with neither the maps nor a dark map's
  alpha, in every stage. On AMD's Windows driver they cost only beside the sea, which itself costs a tier where it has
  no stage of its own.

## The sun, the moons and a mod's maps as runtime tests

Their constants gone (`sunUp`, `moonsUp`, `MATERIAL_MOD_MAPS`): 16 tuples from 128. On both drivers every kernel holds
what the old tuple with all three on held. No picture of 74 moved past the denoiser's noise, and ten repeat pairs
agreed.

| machine | what `d3503eccd0` cost, the frame |
|---|---|
| handheld | vanilla +0.2% to +0.7%; the Repack's ship at noon +1.6%, its landing +9.6% (112 to 128 registers) |
| Windows, AMD | vanilla +0.6% to +1.7%; the Repack +0.9% to +1.9%, `direct` +6.7% in the guild |

## The sea stays a constant

- **As a runtime test of the water level** it cost the handheld 0.1 to 0.4% of a frame, an eighth of the water's stage,
  and AMD's Windows driver 0.8 to 1.2% outdoors and 4.1 to 4.4% indoors, where the landing and `panes` ran about a
  quarter longer for a sea the room does not have.
- **What it holds on AMD's Windows driver** is the depth under water in `panes` (243 registers to 192 without it),
  `direct` and the ambient's stage, and in the eye's stage the stop at the sea itself (110 to 96).
- **That driver's register count is not a function of what a kernel computes**: the same code with a literal `false` for
  the constant held 110 where the constant's kernel held 96. A constant's cost there is read in time.

## A dark map's alpha out of coverage

Its read is gone from the candidate test. Every kernel holds what the tuple without it held, exactly on RADV and at or
under it on AMD's Windows driver, and no picture of 74 moved. Over 74 places a dark map's alpha falls below solid on one
material of the Repack, a glow sheet on three placements, and on none of vanilla's or the PBR stack's.

## The maps in the bounce and the landing

- **The bounce's maps are the eye's hit's**: its normal map 16 registers, its lobe the other 16.
- **The landing's are its own lobe**: without the lobe every tuple holds what it held without the maps, 96 for 112, its
  light dropped or made diffuse alike; the normal map alone moves nothing.
- **So the landing reads no normal map and takes its lobe as diffuse.** On AMD's Windows driver 112 falls to 96, and
  beside the sea and a relief 127 to 112. On a high-end NVIDIA laptop GPU it holds 96 registers and 384 bytes of shared
  memory in every tuple; its glow taken past the gather took 1408 bytes.
- **The picture**: vanilla unmoved; every picture's mean on the PBR stack within 0.64%, the rooms brighter, where a
  metal's bounce now carries its lobe's light.

## The tiles each fact stands on

The share of 8 by 4 tiles holding any pixel of each at `34533cd2c0`, median and range over the views:

| content | maps | relief | sea |
|---|---|---|---|
| vanilla | — | — | 8% (0–100) |
| the Fullrest Repack | 6% (0–89) | 1% | 1% (0–99) |
| the PBR stack | 99.5% (1–100) | 95% | 6% (0–100) |

The Repack wears its maps on few tiles, none in most rooms, yet every one of its frames ran the tuple with the maps.

## The eye's hit stored, and resolved in `direct`

The trace stores its solid's hit; `direct` resolves it, marches its relief and writes the eye's channels:

| stage | no maps | maps | maps and a relief |
|---|---|---|---|
| visibility | 96 → 96 | 128 → 96 | 128 → 96 |
| water | 144 → 144 | 160 → 144 | 144 → 144 |
| direct | 96 → 96 | 112 → 128 | 128 → 144 |

- **The resolve holds 128 with the maps wherever it stands**, so a shading stage of its own would hold it too.
- **A relief's last tier is its march's depth** (`Surface::mReliefMarched`), kept through the rest of the resolve to be
  stored; stored as nought, the tuple holds 128.
- **The trace and the water's stage then read the maps in every tuple**, at 96 and 144 registers as before.
- **On a high-end NVIDIA laptop GPU** the trace holds 80 to 94 registers where the maps' tuples held 128.

| machine | content | frame | trace | `direct` | water |
|---|---|---|---|---|---|
| handheld | vanilla | −0.7% | −7 to −11% | +1 to +2% | −11% |
| handheld | Repack | −0.5 to −1.7% | −19 to −20% | +10 to +11% | −19% |
| Windows, AMD | vanilla | −0.1 to −0.6% | −6 to −7% | −4 to +3% | −13 to −15% |
| Windows, AMD | Repack | −0.1 to +0.3% | −8 to −13% | +8 to +10% | −12% |
