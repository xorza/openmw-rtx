# Lamps with no body in the air — 2026-12-04

What a light record with no model drew in a cell's fog, and what each way of taking it out cost, for
`architecture.md`, "A lamp with no body is not seen in the air" (GitHub #92). Pictures at 1920 by 1080 with the
upscaler off, the release build, on a high-end NVIDIA laptop GPU; a difference is the worst channel of 255 and the
share of the pixels that moved at all.

- **What was seen.** In `Ilunibi, Carcass of the Saint` a ball of teal light hung over each stretch of the pool, with
  nothing at its centre. Each stood at a `Blue Water Ref 256_ripple`: colour (33, 190, 199), radius 256, no model. The
  cell's fog density is 1.0.
- **Why a ball.** The air integrates every lamp along a froxel's ray (`lampsInAir`) and turns it toward the eye by the
  fog's phase, which peaks forward: a point's light in fog is brightest along the line to the point, so the fog draws
  the point. A lantern's ball has a lantern in it.
- **How much content.** Morrowind with both expansions holds 676 light records, 196 of them with no model (17
  negative). Those are placed 5,127 times, against 16,631 placements of a light with a model, in 584 cells, 538 of
  them interiors. The most placed: `blue coast ref 1024` (1,614), `bc mushroom 256` (309), `eggsack_glow_256` (270),
  `bc mushroom 64` (244), `ghostgate glow` (208), `dark_128` (172), `blue water ref 256_ripple` (163).
- **Upstream marks the same lights.** `SceneUtil::addLight` sets `LightSource::setEmpty` on a light whose model holds
  no geometry and no particle system, and its light manager keeps an empty light out of the list its post-processing
  shaders read.
- **Three ways out, at six places**, each against the frame before:

  | place | every lamp out of the air | lamps with no body out of the field | lamps with no body out of the eye's share |
  | --- | --- | --- | --- |
  | Ilunibi, the reported place | 189, 79.91% | 95, 79.11% | 95, 78.98% |
  | `balmora-fog-night` | 228, 56.24% | same | same |
  | `heran-tomb-mist` | 223, 75.08% | same | same |
  | `probe-guild-planter` | 70, 14.28% | same | same |
  | `seyda-neen-customs` | 82, 46.20% | 81, 26.52% | 81, 26.46% |
  | `ahemmusa-yurt` | 85, 61.14% | same | same |

  With every lamp out, Balmora's lanterns lost their glow in a foggy night and the tomb's mist went unseen. At
  Ilunibi the last two columns are one picture: no pixel more than 8 of 255 apart.
- **An even phase for such a lamp** left a faint haze where each ball stood: the point is still the brightest place
  on its ray.
- **Out of the field is more than out of the fog.** The field is also what lights a puff and a gathered see-through
  layer (`puffLight`, `gatheredLight`). Over every view, `dubdilla-crystal` moved by 228 of 255 on 15.17% of its
  pixels with such a lamp out of the field, the crystal's lit face gone dark, and by 43 on 13.25% with it out of the
  eye's share alone, 0.01% of the pixels by more than 8; `vivec-canalworks` by 149 on 18.54% and by 109 on 16.36%.
- **What the rule moved, over every view.** `vivec-canalworks` lost a ball beside each spout of its `blue water ref`
  lights, and `seyda-neen-customs` a bright patch in front of a tapestry, from three `flame light` records (colour
  (255, 140, 40), radius 128, no model). `dubdilla-crystal` and `addamasartus` (5 of 255 on 6.53%) lost a haze. The
  shore's views moved by 2 to 8 of 255 on under 2.5% of their pixels, the coast's `blue coast ref 1024`.
  `balmora-fog-night` and `heran-tomb-mist` did not move.
