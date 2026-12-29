# A far land on a float grid — 2026-12-05

Issue #98: parts of a person wobble in Skyrim: Home of the Nords and Project Cyrodiil. Reproduced and followed to its
cause in the renderer, then through the harness, the physics, a script's moves and the ground trace. The desk, a large
mod list that loads both lands, the upscaler off, 1920x1080 at 60 degrees: a pixel is 0.048 units at 45. Far is cell
−119, 11 at x −966,937, near is by Seyda Neen.

## What was seen and what held it

- **A resting head stepped a pixel or more a frame while the scenery stood**: from one frame to the next its motion
  changed by 0.65 px at the median and 3.72 at the most far out, against 0.012 and 0.04 near.
- **A float past 524,288 steps by 0.0625 and past 1,048,576 by 0.125**: 1.3 px at 45 units. Near Seyda Neen it steps by
  0.001 to 0.0078.
- **A placement was narrowed to floats in the world's own coordinates**, and the eye as well. A part that hangs rigid on
  a bone is an instance, so each moved on the grid by itself; a skin's bones are composed in the skeleton's space and
  bend smoothly.
- **Of 55 land legs a sampled tour of that content flies, 16 stand on a grid of 0.0625 or coarser.**

## What others do

- **Relative to the camera every frame**: Unity's
  [HDRP](https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.0/manual/Camera-Relative-Rendering.html)
  and Unreal's [translated world
  space](https://dev.epicgames.com/documentation/en-us/unreal-engine/large-world-coordinates-rendering-in-unreal-engine-5).
- **Relative to a tile**: Unreal's `FLWCVector`.
- **Doubles made of two floats in the shader**: Unreal's `DoubleFloat`, at "a substantial performance cost", and
  [Godot](https://docs.godotengine.org/en/stable/tutorials/physics/large_world_coordinates.html). Neither reaches a
  ray's traversal: a top level takes twelve floats and nothing else.
- **How far floats are trusted**: Godot recommends steps of at most 0.0002 m in first person. At 70 units to the metre
  that is 0.014 units, which Vvardenfell's own edges already pass.

## The scene's space begun at the nearest corner of the cell grid

Over `856d7ba07c` (`docs/scene.md`):

- **The far head rests as the near one does**: 0.006 px at the median and 0.08 at the most.
- **Refused: every row about the frame's corner.** Each change of corner rewrote every row. The desk's fifth land leg
  went from 1.48 ms of placing at the worst to 22.19, and the handheld's land legs from 6.21 to 16.18, with a room's
  worst frame at 216.5 ms.
- **A row about the corner nearest its own place writes nothing there**: that leg's placing 0.48 ms at the median and
  1.39 at the worst, for six MiB more of device memory.
- **The pictures move by a rounding**: 59 of 84, by more than 4 of 255 on 0.14% of a picture's pixels at the most.
  `repeat` agreed over ten pairs.

## The eye's place and the body's

- **The harness held a flight's eye in floats**, so 0.0833 units a frame came out as steps of 0.0625, 0.125 and 0.0625.
  Kept in doubles its steps are even.
- **The body's place was the game's float**, narrowed on its way from the physics to the reference and again in the
  scene node the camera follows. Upstream holds this open as OpenMW #4175.

A walk by the game's own controls, filmed at 77 frames a second against the physics' 60, over `ac940d99a5`:

| | far, before | far, after | near, before | near, after |
|---|---|---|---|---|
| speed, units a second | 93.925 | 92.235 | 92.240 | 92.235 |
| a step off the last, median | 0.0630 | 0.00000005 | 0.0078 | 0.00000005 |
| the same at the most | 0.1252 | 0.0000003 | 0.0157 | 0.0000003 |

- **The solver's floats cost speed and the hand-over's cost the picture**: far out the body walked 1.8% fast.
- **The solver and the hand-over in doubles were not enough**: the scene node still kept floats
  (`SceneUtil::PositionAttitudeTransform`).
- **With the node in doubles too, a step still stood 0.025 units off the last**: `interpolateMovements` blended two
  places by float weights that do not add to one. The step scaled and added ends it.
- **At 75 frames a second a film showed none of it**, since 93.75 units a second are twenty whole steps of the grid.

## A script's move by an offset

`OpMoveWorld` adds the pace times the frame's length to the record's place. The Repack has 180 scripts that move a
reference so, and 355 placed references they move, 11 of them outdoors along x or y. Two are lost whole: the doors of a
sinking ship at Narsis, moved 0.0019 and 0.0028 units a frame where a float steps by 0.03125.

Measured in the debug flavour over `31d306c0e8`, before a reference owned its place in doubles and after:

| asked, units a second | frames a second | before | after |
|---|---|---|---|
| 2, far | 60 | 3.75 | 2.0000 |
| 2, far | 144 | 0 | 2.0000 |
| 0.112, far, turned on the same frames | 60 | 0 | 0.1120 |
| 40, far | 77 | 38.5 | 40.0000 |
| 4, near | 144 | 3.9375 | 4.0000 |

`SetPos` lands an actor on the place asked, where it had landed up to 0.03 units off.

## Standing a body on the ground

`World::adjustPosition` put the body's x and y back on its record's floats, −966,944.365 to −966,944.375. It now
replaces the height alone. Every actor is stood so once, and 15 of 84 vanilla pictures differ for it: 10 by one step of
255, and at the most by 17 of 255 on 0.02% of a picture's pixels.
