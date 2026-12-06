# A far land on a float grid — 2026-12-05

What issue #98 reports — parts of a person wobbling in Skyrim: Home of the Nords and Project Cyrodiil — reproduced,
measured against a place by Seyda Neen, and followed to what holds it, to choose a design and not one more fix. The
release build at `856d7ba07c` on the desk, a large mod list that loads both lands, the upscaler off unless said,
1920x1080 at the harness's 60 degrees: a pixel is 0.00107 of a radian, 0.048 units at 45.

## What is seen

- **A resting head steps a pixel or more a frame while the scenery stands**: `film` holding three seconds on an NPC
  45 units off, the camera still. At `-119,11` (x −966,937) the head's motion from one frame to the next changed by
  0.65 px at the median, 2.18 at the 90th percentile and 3.72 at the most over the first two seconds, and turned back
  against the frame before by over half a pixel nine times; by Seyda Neen (x −8,604, y −70,205) 0.012, 0.03 and 0.04,
  and never. Both idle, both by phase correlation over the head's box with a sub-pixel peak. The rocks behind the far
  one moved 0.001 px at the most.
- **A slow flight moves in two short steps and a long one**: 20 units sideways along x in four seconds, 0.0833 units
  a frame. The far scenery's steps repeat every three frames, 0.08, 0.08 and 0.24 px on a near rock and 0.03, 0.03
  and 0.07 on far ones, 0.166 px off their median at the 90th percentile; by Seyda Neen a pillar's are 1.13 to 1.17
  px, every frame. 0.0833 units on a grid of 0.0625 is one step, one step, two. The measure reads a shift of under a
  tenth of a pixel short, so the ratio is the grid's and the figures are not.
- **The reporter's video shows the first**: over its second and third seconds the wall and the rock beside the
  person stand to 0.1 px while the head moves by up to 3.8 px a frame at 790 px wide, back and forth.

## What holds it

- **A float past 524,288 steps by 0.0625 and past 1,048,576 by 0.125**: 0.001 by Seyda Neen's x, 0.0078 by its y,
  0.0156 at Vvardenfell's edges. 0.0625 units at 45 is 1.3 px. Of the 55 land legs a sampled tour of that content
  flies, 3 stand on a grid of 0.0078, 15 of 0.0156, 21 of 0.031, 11 of 0.0625 and 5 of 0.125.
- **A placement is narrowed to floats in the world's own coordinates**: the walk composes a node's place in doubles
  under its root and multiplies by the root's as floats (`placed`, `components/rtx/mirror/sceneextractor.cpp`), and
  an instance's row and the top level's are that matrix (`toTransform3x4`). A part that hangs rigid on a bone — a
  head, a hand's weapon, a pauldron — is an instance, so each moves on the grid by itself.
- **The eye is narrowed the same way** (`viewBasisOf`, `components/rtx/frame/camera.cpp`), from a view matrix that
  arrives in doubles.
- **A skin's bones are not**: they are composed in the skeleton's space (`MeshResolver::pose`), so a body bends
  smoothly about a root that stands on the grid.
- **A ray leaving a surface is held**: its start's bound grows with the placement's translation (`placeOf`, NVIDIA's
  bound), 0.12 units and more out there, so the step off a surface is that much longer and nothing meets itself.
- **Not measured**: the upscaler's and the denoiser's reprojection, whose world positions stand on the same grid;
  a first-person arm; a walk.

## What others do

- **The rasterizer under the same game composes in doubles and narrows last**: `osg::Matrix` is `Matrixd`, and a
  drawable's model-view is the product of two of them, so what reaches the card is relative to the eye.
- **The top level takes floats and nothing else**: `VkTransformMatrixKHR` is twelve of them, and the card's traversal
  runs in the space they name.
- **Relative to the camera, every frame**: Unity's HDRP "translates GameObjects and Lights by the negated world space
  Camera position before any other geometric transformations affect them. It then sets the world space Camera
  position to 0", on by default
  ([Unity](https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.0/manual/Camera-Relative-Rendering.html)).
  Unreal's translated world space "was previously intended to increase precision by working relative to the camera
  origin", and "it is safe to use floats when working in TranslatedWorldSpace"; Epic recommends it over the wide
  types, "which results in superior performance while retaining high precision"
  ([Epic](https://dev.epicgames.com/documentation/en-us/unreal-engine/large-world-coordinates-rendering-in-unreal-engine-5)).
- **Relative to a tile**: Unreal's `FLWCVector` is "Tile * TileSize + Offset, where TileSize represents a constant
  value that is defined as 256k", still used by some systems; before 5.4 it "resulted in oscillating precision as
  objects moved through the world" (the same page). Godot names origin shifting for low-end platforms: it "works with
  single-precision floats, but it introduces more complexity to game logic"
  ([Godot](https://docs.godotengine.org/en/stable/tutorials/physics/large_world_coordinates.html)) — the game's logic
  there, which here stays in doubles and is not touched.
- **Doubles made of two floats in the shader**: Unreal's `DoubleFloat` library and Godot's large world build. "Many
  of the math functions in the DoubleFloat math library have a substantial performance cost" (Epic); Godot's shaders
  "do not use double-precision floats for performance reasons" and what a shader computes from a world position by
  itself — triplanar mapping, particles in world coordinates — "will exhibit visible jittering" (Godot). Neither
  reaches a ray's traversal.
- **How far floats are trusted**: Godot's table recommends single precision up to a step of 0.0002 m for a
  first-person game and 0.0005 m for a third-person one "without rendering artifacts" (the same page). At 70 of
  this game's units to the metre those are 0.014 and 0.035 units: the grid past 131,072 is over the first, which is
  Vvardenfell's own edges, and the grid past 524,288 over the second.

## What the cure measured

The working tree over `856d7ba07c`, the same desk, content and measures, a day on: the scene's space begun at the
corner of the cell grid nearest the eye (`docs/architecture.md`).

- **The far head rests as the near one does**: its motion from one frame to the next changes by 0.006 px at the
  median, 0.012 at the 90th percentile and 0.08 at the most, and never turns back; by Seyda Neen 0.005, 0.016 and
  0.07.
- **The slow flight steps as it did**, 0.215 px off its median at the 90th percentile against 0.212: the eye itself
  stood on the grid. The harness held a flight's eye in floats (`TrackPose::mEye`, `CameraDriver::mFlown`) and
  stood a static camera on it, and 0.0833 units a frame out there are steps of 0.0625, 0.125 and 0.0625.
- **Every row about the frame's corner was a hitch at each change of corner**: a sampled tour's land legs fly
  11,000 units a second, half a second a corner. On the fifth leg, 1,548 frames over some 75,000 slots, a frame's placing
  went from 0.57 ms at the median, 1.07 at the 99th percentile and 1.48 at the worst to 0.44, 10.52 and 22.19, its
  upload 20.92 of the worst, and the frame's 95th percentile from 3.68 ms to 7.35; the origin was then held to three
  quarters of a tile, so that was the rarer of two rates.
- **On the handheld the same design was a hitch a player would feel**: a whole tour of the large mod list, held
  against the same tour on the release an hour before. A land leg's placing stood at 4.16 ms at the 99th percentile
  and 6.21 at the worst, at the median over 55 legs, and went to 13.08 and 16.18; 57 findings of a long frame led by
  placing where the release's flight had 13, the worst of them in rooms, 216.5 ms of which placing was 202.3
  with no mesh arrived. The device's zones stood where they were, the air's 99th percentile 3.57 ms against 3.64.
- **A row about the corner nearest its own place writes nothing there**: the same leg's placing 0.48, 1.19 and 1.39,
  and the frame's 95th percentile 4.10 against the release's 3.68 and 4.11 on its two flights. The device's zones
  stand at their medians, `tlas` 0.320 ms against 0.324. Six MiB more of device memory at the world's room: eight
  bytes an instance's row and sixteen a top-level row, a copy a frame in flight.
- **The pictures move by a rounding**: 59 of the 84 at `files/rtx/views.cfg`, the upscaler off, every one outdoors
  and the rooms whose eye stands over half a tile from the world's own corner. A picture's pixels that differ by
  more than 4 of 255 are 0.14% at the most (`red-mountain-crater`), edges; those that differ at all up to 17%
  (`dubdilla-crystal`), by one.
- **Two runs agree**: `repeat` over ten pairs, and four processes over `island-crossing`'s 360 frames, which cross a
  dozen cells. `noise` gives each of its three places the figures it gave before.

## What the eye measured, the harness's and the body's

The working tree over `bef32623b4` on 2026-12-06, the same desk, content and measures: every place the harness holds
kept in doubles (`Stand::mEye`), so a flight's camera stands where the flight asks. The same slow flight, read off
trees some 2,900 units away, where 0.0833 units are 0.027 px; the ratios are the measure's, as above.

- **A flight's eye steps evenly**: its steps by their place in each three frames went from 0.021, 0.040 and 0.021 px
  to 0.0265, 0.0265 and 0.0266, and what a step stands off the median from 0.019 px at the 90th percentile to 0.002,
  0.008 at the most. The steps' correlation with those three frames on went from +0.97 to none that stands out of its
  neighbours'. What a film far out shows unevenly now is the renderer's.
- **The body's eye steps one, one and two**: the same flight seen through the player's own first-person eye, a
  weapon drawn, the body moved under the eye each frame and the camera following it. 0.021, 0.021 and 0.042 px, a
  correlation of +0.97 three frames on, and −0.48 one on. By Seyda Neen through the same eye the steps stand between
  0.044 and 0.049 px with no beat.
- **The body's place is the game's float** (`ESM::Position`), which the harness's move and a walk's physics both end
  in: the movement solver computes in floats, what the physics interpolates in doubles between two steps is narrowed
  on its way to the reference (`interpolateMovements`, `World::moveObject`), and the scene node the camera follows is
  set from it. Upstream holds it open as OpenMW #4175, since 2017.
- **A step of the grid is 1.3 px at 45 units and 0.3 at 200**, by the figures at the top, so at this pace a thing
  45 units off moves 1.3, 1.3 and 2.7 px where 1.8 a frame was asked. Not measured on a near thing: an NPC walked up
  to the body and stood in the middle of the picture.
- **A walk under the physics, by the code's arithmetic and not measured**: steps of a sixtieth of a second along x
  from −966,934.375, frames of a sixtieth give or take half a millisecond and of a 144th, each frame's place the
  blend of the last two steps' as `interpolateMovements` takes it. Narrowed to a float as it is today, a frame's
  step stands off the steady one by 0.044 units at the 90th percentile and 0.062 at the most, 1.3 px at 45 units, at
  150 units a second and at 40 alike. Kept in doubles it stands off by nothing, the steps' own places still floats.
- **And what the solver's floats cost by the same arithmetic is speed, not the picture**: a step's advance rounds to
  the grid, so 40 units a second are walked at 41.25, speeds stand 3.75 apart, and under 1.875 nothing moves.

## What a walk measured, before the body's place was a double and after

`ac940d99a5` and the working tree over it on 2026-12-06, the same desk and content. The body walked by the game's own
controls, a step aside held and not running, seen through its own first-person eye, by a film stepped 77 times a
second against the physics' 60, so that a frame stands between two steps; an instrument of the day, kept out of the
tree, wrote the camera's eye each frame in doubles. 219 frames a leg after the first 90, at −966,944 in cell −119, 11
and at −8,605 and −70,161 by Seyda Neen, collision off and so in the air. The measure is how far a frame's step stands
from the step before it, which is nothing for an even walk.

| | far, before | far, after | near, before | near, after |
|---|---|---|---|---|
| speed, units a second | 93.925 | 92.235 | 92.240 | 92.235 |
| a step off the last, median | 0.0630 | 0.00000005 | 0.0078 | 0.00000005 |
| the same at the most | 0.1252 | 0.0000003 | 0.0157 | 0.0000003 |

- **The far body walked 1.8% faster than the near one**, 1.5625 units a step where 1.5372 were asked, 25 steps of the
  grid: the solver's floats, as the arithmetic above said. After, both walk 92.235.
- **A frame's step stood a whole step of the grid off the last**, 0.063 units, 1.3 px at 45 units, on 168 of 217
  frames. The near walk's 0.0078 is the grid too, a float's step at its y of −70,161.
- **A film at 75 frames a second showed none of it before**: 93.75 units a second are 20 steps of the grid a frame,
  so every frame landed on the grid. It is the pace that hides it, and a frame's length off the steps' that shows it.
- **On the ground the same**: the far median went from 0.063 units to 0.0000001 and the near from 0.0078 to
  0.00000009, over the 43 frames before either body met what stopped it. The far walk's last three of them step up
  to half a unit off the last, before and after, where the body slows against it.
- **The solver and the hand-over alone left the eye on the grid**: the speed was right and a frame's step still stood
  0.0625 or 0.125 units off the last, because the scene node kept its position as floats
  (`SceneUtil::PositionAttitudeTransform`), which the note above took for the hand-over's narrowing.
- **The body moved by the harness under its eye steps evenly as well**, the film the section above took its one,
  one and two from: its steps by their place in each three frames went from 0.0065, 0.0065 and 0.0121 px to 0.0084,
  0.0084 and 0.0083 by one measure over both films, and their correlation three frames on from +0.91 to −0.47. The
  harness moves the body by an offset, which the physics adds to its own place.
- **The node in doubles left a step 0.025 units off the last at the median and 0.072 at the most far out, 0.0018 and
  0.0053 near**, each 2^-25 of the place or so: `interpolateMovements` blended the two steps' places by two float
  weights, `f` and `1 - f`, which do not add to one. The step scaled and added leaves the figures of the table.

## What a script's move by an offset comes to, and what the Repack moves so

`31d306c0e8` on 2026-12-06, by the code's arithmetic in floats as `OpMoveWorld` and `World::moveObjectBy` take it (the
pace times the frame's length, added to the record's place), over ten seconds; and the Repack's load order read by
`esmtool`, every script and every placed reference.

| asked, units a second | x −966,934, 60 fps | 144 fps | 30 fps | x −8,605, 60 fps | 144 fps |
|---|---|---|---|---|---|
| 1 | 0 | 0 | 1.875 | 0.996 | 0.984 |
| 2 | 3.75 | 0 | 1.875 | | |
| 4 | 3.75 | 0 | 3.75 | 3.984 | 3.938 |
| 10 | 11.25 | 9 | 9.375 | 10.020 | 9.984 |
| 40 | 41.25 | 36 | 39.375 | 40.020 | 39.938 |

- **180 scripts move a reference by an offset, and 355 placed references are moved so**: 24 of them outdoors, 11 of
  those along x or y, the rest along z, where a float steps by under 0.001 units at any height the content has.
  Indoors 74 are moved along x or y, none standing past 9,888 units on that axis.
- **Two outdoors stand where the move is lost whole**: the doors of a ship that sinks at Narsis
  (`TR_m7_HH_Alvynu_7_ShipSink_sc`), at y −407,286 where a float steps by 0.03125, moved 0.112 and 0.168 units a
  second along y for 10.7 seconds, 0.0019 and 0.0028 units a frame at 60 frames a second. The same script turns
  them on the same frames.
- **Cyrodiil's three that move along x stand indoors**, at x 3,847 and 4,229.
- **`SetPos` on an actor far out lands off the place asked**: its offset is the difference of two of the record's
  floats, and the physics adds it to a place that is none since `31d306c0e8`. From −966,934.345 to −966,900 it lands
  at −966,899.97; the record reads −966,900.

## What a script's move measured, before a reference owned its place and after

`31d306c0e8` and the working tree over it on 2026-12-06, the desk, the Repack, the debug flavour: the
figures are places and no timings, and those before are the arithmetic's to the digit. An instrument of the day, kept out of the tree, moved the reference nearest the body along x on every
measured frame as `OpMoveWorld` does, the pace times the frame's length in floats through `World::moveObjectBy`, and
wrote its record and its scene node; four seconds a run, a firepit at x −966,805 and a candle at x −8,605.

| asked, units a second | frames a second | before | after |
|---|---|---|---|
| 2, far | 60 | 3.75 | 2.0000 |
| 2, far | 144 | 0 | 2.0000 |
| 0.112, far, turned on the same frames | 60 | 0 | 0.1120 |
| 40, far | 77 | 38.5 | 40.0000 |
| 4, near | 144 | 3.9375 | 4.0000 |

- **The arithmetic above is what runs**: every figure before is the table's.
- **A turn on the same frames leaves the place**: the pace holds while the reference turns 0.24 radians, as the Narsis
  doors are turned and moved together.
- **`SetPos` lands an actor on the place asked**: the body nudged 0.01 units off a float and set to x −966,910 stood
  at −966,909.99 before and at −966,910 after, its record −966,910 both times.
- **The harness's own move of the body took its offset from the record**: under a film's track the body crept 0.005
  units a frame from the eye and fell back a float's step, over 0.06 units; taken from the place it stands on the
  eye, −966,944.37, on every frame.

## What standing a body on the ground measured

`20f89fb983` and the working tree over it on 2026-12-07, the desk, the Repack, the debug flavour, a still stand at
−966,944 in cell −119, 11. An instrument of the day, kept out of the tree, moved the body 0.01 units along x off its
float on one frame and called `World::adjustPosition` on it twenty frames later, as turning its collision on does.

- **Before, the body went back to its float**: from −966,944.365 to −966,944.375.
- **After, it stays**: −966,944.365 before the call and after it.
- **And its height is the trace's own**, 8,352.80650 where the float it went through held 8,352.80664; a second trace
  from where the first stood it lands 0.000002 units under, the float part of its 8,192 units' reach the tracer
  keeps.
- **Every actor is stood so once, and 15 of the 84 pictures of `shot --views=all` differ for it**, vanilla, the
  upscaler off, against the same run at `20f89fb983`: 10 by one step of 255 on up to 0.11% of their pixels, within
  the denoiser's noise on the card, and 5 by more, `seyda-neen-ship-armed` the most at 17 of 255 on 0.02% and
  `seyda-neen-ship-dawn` the widest at 5 of 255 on 0.12%. With the wakes pressed at the record's floats again the
  same 15 differ by the same figures, so none of it is the ripples'.
