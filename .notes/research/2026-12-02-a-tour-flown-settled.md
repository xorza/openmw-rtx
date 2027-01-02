# A tour flown settled — 2026-12-02

Why a tour's hand-overs were its longest frames on the handheld. A run whose frame clock states its step is
settled unless it says otherwise (`MWRender::RunSetup::mSettled`): each hand-over issues every operation it has,
where the game's shares hold a frame to 16 MiB uploaded, 8 MiB copied, a million triangles built and 64 tight
copies; every texel and block asked is waited for; and a walk waits for the cell it adopts. A tour states its step
and said nothing, so it flew settled.

The handheld's PBR legs 10 to 12, release builds at master `760c6ceda9` and at `0a0d21f49b` with the tour
unsettled, two flights each:

| a flight | settled | unsettled |
|---|---|---|
| faults, cells outrun | 0, 0 | 0, 0 |
| a hand-over's worst by leg, ms | 96, 186, 76 and 69, 69, 59 | 18, 29, 18 and 19, 31, 26 |
| a hand-over's p99 by leg, ms | 18.7, 10.7, 8.8 and 20.0, 10.4, 9.7 | 8.9, 7.8, 7.5 and 9.3, 7.7, 7.3 |
| worst frame by leg, ms | 148, 274, 113 and 126, 138, 112 | 147, 136, 114 and 145, 126, 113 |
| a leg's p99, ms | 96.8, 96.8, 93.1 and 97.0, 96.8, 89.8 | 96.1, 92.8, 88.4 and 96.3, 92.0, 88.7 |
| bytes copied a flight, MiB | 86, 84 | 32, 33 |
| measured frames a stand-in drew, by leg | 122, 15, 13 and 118, 15, 13 | 157, 20, 19 and 163, 22, 20 |
| crossings held, ms a flight | 3448, 3464 | 3555, 3533 |

- **The hand-over hitch was the tour's**: unsettled, no hitch among a flight's three worst is led by the
  hand-over, and each is the game's own change of cells or the wait for the frame behind.
- **Content stands over more frames**, as the game stands it: a stand-in is drawn on a third to a half more measured
  frames.
- **Every figure of a tour before this is of a settled flight**, the hand-over's, the copies' and the hitches'
  among them, and is held against no flight after it.

## The twelve legs, unsettled

Legs 1 to 12 on the handheld, three flights settled at `760c6ceda9` and three unsettled, the figures a tour is
held to from here:

| a flight | settled | unsettled |
|---|---|---|
| faults, cells outrun | 0, 0 | 0, 0 |
| the legs' p99 median, ms | 92.7 to 94.7 | 90.5 to 91.4 |
| the frame's median, ms | 28.68 to 28.72 | 28.69 to 28.76 |
| a hand-over's p99, the legs' median, ms | 10.0 to 10.3 | 8.1 to 8.2 |
| a hand-over's worst, ms | 89 to 105 | 55, 56, 154 |
| the three worst frames, ms and what led them | 257, 226, 220; 222, 209, 205; 204, 183, 179: the hand-over but one | 173, 169, 166; 278, 169, 164; 187, 168, 167: the game's change of cells and the wait for the frame behind |
| bytes copied, MiB | 250 to 287 | 117 to 119 |
| drains given up | 9 to 11 | 2 to 5 |
| measured frames a stand-in drew | 190 to 195 | 234 to 247 |
| measured frames a mesh stood nothing | 12 to 20 | 6 to 27 |
| textures raised a level in view | 12853 to 12907 | 12584 to 12755 |
| crossings held, ms | 10483 to 11019 | 10342 to 10505 |

- **Two frames are still the renderer's**: a crossing held 214.5 ms, the worst frame of the three flights, and a
  hand-over of 154.4 ms on leg 11, 34 MiB uploaded on that leg's fullest frame against a share of 16. Each once
  in three flights, and neither looked into.
