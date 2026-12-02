# A storm's air — 2026-12-02

Why an ash storm showed the land cells away (GitHub #89), and what a weather's air is measured over since
(`docs/architecture.md`, "A weather's air is measured over its record's share of the reach"). Vanilla content, debug
builds for the pictures and release builds for the timings, around master `260110017a`.

## The record's depth, over the reach whole

A weather records a fog depth, which the original engine draws as a ramp clear to `view * (1 - depth)` and gone at
`view`, a view of 7168 units at the most. The open air's extinction took that ramp over the reach the world is built
to, so every weather thinned as the reach was raised, and a storm stayed 1.46 times clear weather's air:

| the reach, cells | an ash storm half gone at, cells | left of what stands three cells off |
|---|---|---|
| 4 | 1.80 | 0.31 |
| 10 | 4.50 | 0.63 |
| 30 | 13.50 | 0.86 |

The original's own ash storm is half gone at 3226 units, 0.39 of a cell, and lets nothing through at 7168. From
above a town in the ashlands, looking at a fence two to three cells off: hidden hills at four cells, the fence plain
at ten, a clear day tinted red at thirty.

## The weather's air ended at the volume

The eye's ray took the weather's air from the fog's volume, which reaches 30000 units, and no air past it; a mirror's
leg took it in closed form over its whole length. The reach was four cells, 32768 units, when the volume was sized,
and ten since `5294b2c3ec`:

| clear weather | left at 30000 units | left at eight cells, by its ramp | left at the reach, by its ramp |
|---|---|---|---|
| over 10 cells | 0.68 | 0.43 | 0.35 |
| over 30 cells | 0.88 | 0.75 | 0.35 |

So past 3.7 cells everything stood behind the same air however far it was, until the world's edge closed over the
last quarter of the reach.

## What the field does

- **MGE XE scales a distant fog by a ratio and an offset a weather**
  ([`inidata.h`](https://github.com/Hrnchamd/MGE-XE/blob/master/src/mge/inidata.h),
  [`DistantLand::adjustFog`](https://github.com/Hrnchamd/MGE-XE/blob/master/src/mge/distantland.cpp)):
  `fogEnd = max(0.875, ratio * end)` cells, the floor so that it "does not scale closer than vanilla Morrowind", and
  `fogStart = ratio * start - offset * fogEnd`, both blended linearly across a change of weather. Its ratios are held
  within 0.001 and 2 and its offsets within nought and 200%. It ships clear 1 and 0, cloudy 0.9 and 0, foggy 0.2 and
  30, overcast 0.7 and 0, rain 0.5 and 10, thunderstorm 0.5 and 20, ash storm 0.25 and 45, blight 0.25 and 50, snow
  0.5 and 40, blizzard 0.16 and 100, over a fog of two to five cells and a draw distance of five.
- **It does not draw less under a storm**: the far plane stays at the draw distance, and a clip plane at the fog's
  end stands under water and indoors alone, "to save fillrate".
- **Every OpenMW weather record carries the pair** (`distantLandFogFactor`, `distantLandFogOffset`,
  `files/data-mw/scripts/omw/esmfallbacks.lua`), which a Lua script may set, blended by the weather manager as the
  depth is: ash storm 0.2 and 50, blight 0.2 and 60, blizzard 0.16 and 70, the rest as MGE XE's. Its rasterizer
  reads them under `[Fog] use distant fog` alone, as `end = factor * (1 - offset) * end`.
- **Unreal's volumetric fog is a part of its exponential height fog**, computed over a view distance in a volume of
  limited slices, the height fog's density its global density
  ([Volumetric Fog](https://dev.epicgames.com/documentation/en-us/unreal-engine/volumetric-fog-in-unreal-engine)).
- **Koschmieder**: a visual range is 3.912 over the extinction, at a contrast of 2%
  ([Visibility](https://en.wikipedia.org/wiki/Visibility)).

## A weather's ramp, by its record

MGE XE's two lines, with the reach for the fog's end and the record's own depth for where clear air starts: the ramp
ends at the factor of the reach, never nearer than 7168 units, and its depth is the record's and the offset summed.
Over ten cells, by day:

| a weather | its ramp ends at, cells | half gone at, cells: before | since | left of what stands a cell off: before | since |
|---|---|---|---|---|---|
| clear | 10.00 | 6.55 | 6.55 | 0.90 | 0.90 |
| cloudy | 9.00 | 6.40 | 5.76 | 0.90 | 0.89 |
| overcast | 7.00 | 6.50 | 4.55 | 0.90 | 0.86 |
| rain | 5.00 | 6.00 | 2.75 | 0.89 | 0.78 |
| thunderstorm | 5.00 | 5.00 | 2.00 | 0.87 | 0.71 |
| snow | 5.00 | 5.00 | 1.50 | 0.87 | 0.63 |
| foggy | 2.00 | 5.00 | 0.70 | 0.87 | 0.37 |
| ash storm | 2.00 | 4.50 | 0.45 | 0.86 | 0.22 |
| blight | 2.00 | 4.50 | 0.42 | 0.86 | 0.19 |
| blizzard | 1.60 | 1.24 | 0.16 | 0.57 | 0.01 |

An ash storm over four cells is half gone at 0.20 of a cell, its ramp held at the original's 7168 units; over ten at
0.45; over thirty at 1.36, where it still shows the fence. A foggy night, depth 1.9, is half gone at 0.32 of a cell.

## The air past the volume

Charged in the layer's closed form from the volume's reach to where the world is built, for a ray that finds nothing
as well. A mirror's leg crosses the weather by the same ranges from the eye: banked within the volume's reach, even
past it, and no farther than the world is built.

- **Read once at the stretch's middle, as a leg reads it, the band drew plumes across the sky**: a stretch of up to
  fifty thousand units took one bank's or one gap's coverage whole. Past the volume the air is even, the band at
  its mean.
- **What it costs**, the handheld at 960x540, four places of ten seconds, each zone's share of the mean frame:

| the eye's stage, ms | a deck | a town in the ashlands | the cantons | a guild's hall |
|---|---|---|---|---|
| before | 5.966 | 3.401 | 6.248 | 2.385 |
| the band read for every pixel | 6.023 | 3.453 | 6.291 | 2.447 |
| the band read behind a branch | 5.976 | 3.409 | 6.248 | 2.385 |
| even air, one path | 5.973 | 3.406 | 6.256 | 2.391 |

  The other stages stood within 0.3% across the four runs, and the frame's median within 0.1 ms. On the desk the
  first of them stood within the card's drift of the run before it, 1% a zone with the clock 1% down.

## What moved

`shot --views=all --upscaler=off` against the commit before: 24 of 84 pictures, every one out of doors, and no
room's. The fog at night moved most, by 1.9% of the scale on average and 135 of 255 at the worst pixel, and the
storm at night by 49 of 255; a clear day by 0.03 to 0.45% on average, in what stands past the volume and in the sky's
lowest degrees, its worst pixel 2 to 121 of 255 on a glint or a thin edge.
