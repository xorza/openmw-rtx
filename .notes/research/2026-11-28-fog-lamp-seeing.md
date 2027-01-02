# A lamp behind a wall in the fog — 2026-11-28

Prompted by a halo on a Balmora stair's wall on a foggy night, with Glow in the Dahrk's meshes loaded: a soft disc
where `light_de_streetlight_01` hangs on the building behind the stair, some 360 units out along the eye's line.

## What made it

Each froxel weighs every lamp's light into its air (`lampsInAir`), draws one lamp by that light, casts one shadow ray
to it, and keeps what the ray found over about ten frames. The streetlight's own rays were blocked: counting only the
froxels that drew it, no halo. Taking the streetlight out of the air, or charging the lamps' light at an even phase,
took the halo away too.

- **The share seen was charged at the mix's phase.** The lamps' light was turned toward the eye by their mean phase,
  which the streetlight, straight ahead and bright, held at the fog's forward peak; the share seen was mostly what the
  rays to the dim lamps the air does see found. Their light went out at the streetlight's peak.
- **And the share was averaged over the neighbouring columns** and laid over each one's own lamps: a column whose
  light is a hidden bright lamp took the share its neighbours saw of dim ones.

## What was tried

A synthetic case holds both: a black wall no column sees past, a lamp twenty units behind it on the eye's axis, and a
dim lamp in front lighting the same froxels. The centre pixel is to read the dim lamp alone, 108.

| hidden lamp | committed | ratio estimator, one draw by light | one draw by light × (1 + phase) | a draw each, neighbours weighed by light | a draw each, the froxel's own |
|---|---|---|---|---|---|
| full | 255 | 161 | 163 | 157 | 93 |
| a hundredth | 176 | 128 | 127 | 125 | within 3 |
| a thousandth | 119 | 114 | 114 | 114 | |

- **Heitz, Hill and McGuire's ratio estimator** (2018, sections 3.3 and 3.5), the shadowed and the unshadowed light
  filtered alike and divided after, with one draw by light: the same at 64 and at 512 frames, so a bias. One draw
  serves two readers, the eye (light times a phase that peaks some four thousand times over the even one) and a puff
  (light alone); whichever it is drawn by, the other's samples weigh unequally, and a ratio of sums over the history's
  fixed window is biased by about one over how many times the rare lamp is drawn in it.
- **A draw each**, the eye's by light turned toward it as volumetric ReSTIR's target holds the phase (Lin, Wyman and
  Yuksel 2021), a puff's by light: each reader's samples weigh alike, and each froxel's estimate is unbiased.
- **But not averaged over neighbours as a ratio**: laid over this froxel's light, their shares carried the hidden
  lamp's peak as far as the two lights differed (157 above). Averaged as light instead, the air beside an edge that cut
  a neighbour's stretch short brightened by 15% (`theLampLightBesideAnEdgeHoldsStillAndAsBrightAsOpenAir`).
- **The froxel's own share over its frames** reads the dim lamp within three at a hundredth. At full the eye draws the
  dim lamp so seldom that most windows hold none of it, and the air reads fifteen under the dim lamp alone, where the
  committed estimators glowed to the top of the range.
