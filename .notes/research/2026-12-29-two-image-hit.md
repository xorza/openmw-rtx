# Two images per hit — 2026-12-29

A stored hit held a triangle, barycentrics, origin, direction, distance and cone width in three images. It now holds the
triangle, the barycentrics and one texel of the ray, the width in its first component. The release harness visited the
ship, the ship at dawn and the guild; a triple follows those views, and a range spans the changes in the three. The
hosts, the resolutions and the spread of repeated controls are in
[the stage traffic note](2026-12-29-stage-traffic.md#repeated-controls).

## What crosses the boundary

- **The placement needs the triangle and the two barycentrics, the material the direction and the width.** The eye's
  origin comes exactly from the pixel and the camera, the surface channel already has the distance, and the water walk
  needs the distance only until it reaches a solid, when the same word takes the width.
- **One 16-byte texel fewer a stored hit**: 14.06 MiB an image at 1280x720. With several bounce rays, keeping the solid
  for the next ray had needed a second such image.

## The layout chosen

The width first and read after the shadow queries, both sides with the final landing list and the paired noise reads:

| host | FPS | visibility | direct | bounce | landing |
|---|---|---|---|---|---|
| desk | 198.33 → 201.87, +1.78% | −3.8% to −2.3% | −6.8% to −4.0% | −4.0% to −2.2% | −4.7% to −1.8% |
| handheld | 13.64 → 13.72, +0.58% | −1.4% to −0.7% | −0.8% to +0.7% | −1.9% to −1.2% | −1.2% to −1.0% |
| integrated | 20.81 → 21.02, +1.01% | −0.7% to −0.6% | −3.5% to −2.7% | −1.6% to +1.8% | −2.7% to −0.5% |

With four bounce rays the gain is 2.87%, 0.93% and 1.04%. On the handheld the guild trades a longer direct pass for a
shorter bounce: `direct` +0.7% and the frame's median −0.4%, at four rays +2.1% and −0.3%.

## What was refused

- **The landing's hit alone made smaller**: +1.23%, +0.63% and +0.14%, against +1.55%, +0.78% and +0.37% for both hits.
- **The width last and held through the queries**: `direct` to +5.1% on the integrated card, whose frame gained nothing
  (−0.03%). The width first, or read late, takes that back; the two together did best there.
- **The ray loaded ahead of the triangle**: nothing on the integrated card (−0.03%), and no better elsewhere.
- **The throughput kept live across the queries**: +1.26% on the desk where the plain form gave +1.70%.
- **The second sky leg skipped where the first already reached the sky**: less `direct` on the desk, but the frame moved
  by +0.247%, −0.018% and −0.062% at one ray and by nothing at four. The original loop stays.

## Traffic

On the handheld, by RADV's counters, the smaller record alone, MB a frame:

| | before | after | change |
|---|---|---|---|
| writes | 489.8 / 491.5 / 401.9 | 471.6 / 473.4 / 378.1 | −3.72% / −3.69% / −5.92% |
| reads | 1001.1 / 1159.6 / 525.8 | 970.1 / 1130.5 / 500.2 | −3.10% / −2.51% / −4.88% |

## Against the branch start

The landing list, the paired noise reads and the smaller hit together:

| host | FPS |
|---|---|
| desk | 194.55 → 201.46, +3.55% |
| desk, the Repack | 129.79 → 130.70, +0.70% |
| handheld | 13.53 → 13.73, +1.51% |
| integrated | 20.58 → 21.01, +2.12% |

The handheld's traffic fell from 1,445.5 to 1,308.0 MB a frame, 9.52%, and under the PBR stack from 1,731.1 to 1,585.9,
8.39%. The two controls round the trials stood within 0.21% of each other.

Every rendered channel matched on 135 raw and 120 reconstructed frames: the armed eye, a waterline, a submerged view,
two and four rays with mapped materials, the Repack with the shader variants off, indirect light off, FSR and DLSS.

## Night-Eye's lift between the stages

- **The lift stored in the final channel moves pixels**: at 957x539, exposure 1 and Night-Eye 81, 4 and 2 pixels on the
  ship and 34 and 32 in the guild moved by one code value on two successive frames. A selection, a boolean mix, two
  stores and a store with no explicit half conversion all gave the same counts; the cause is not known.
- **Its integer stores guarded, or the bounce's four-word slot used again**: the channels held, and the best gain was
  0.10% of a frame, with the desk's visibility up to 2.4% slower.

## The turns of a query loop

`direct` and the path's end both walk four possible legs, and a dry scene has no second leg through water. All four
forms drew the same 27 frames of three rays:

| form | desk | handheld | integrated |
|---|---|---|---|
| the scene's dry turns skipped | +0.60% | 0% | +0.06% |
| a list a lane of the turns still owed | +1.27% | +0.10% | −1.05%, the landing to +14.1% |
| the subgroup's union of them | +0.60% | −0.85% | −2.21% |
| that union as a guard on the four turns | +0.76% | −0.92% | +0.48% |

No form helps every card, so the order stays. Both subgroup forms cost the handheld's `direct` at least 4.5%.
