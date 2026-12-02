# The eye at a cut — 2026-12-02

What the frames around a cut show since a frame with no past takes the exposure it meters (`docs/architecture.md`,
"A frame with no past is shown at what it meters"). A debug build at master `5c7a2f8c79` on the desk's high-end
NVIDIA laptop GPU, vanilla content, with a temporary log of the mean of every traced frame's picture, its three
channels as the display's bytes, for eight frames from a cut and every tenth after. `bench --warmup=0` over nine
stops, an exterior and an interior in turn: each stop is a teleport, and the harness tells a cut on every frame of
a stop's wait for its world, so the last of them is the cut read here.

## The first shown frame against the frames after

| a stop | the cut's frame | the next seven | 90 frames on |
|---|---|---|---|
| a ship at noon | 90.1 | 90.1 to 89.8 | 89.9 |
| a guild's hall, from that noon | 21.5 | 21.4 to 20.8 | 20.9 to 21.1 |
| a town by day | 88.5 | 88.5 to 88.4 | 88.2 |
| an unlit tomb | 34.1 | 34.3 to 33.8 | 33.4 to 33.6 |
| a canton by day | 73.9 | 73.9 to 73.8 | 74.0 |
| a yurt lit by lanterns | 47.0 | 47.0 to 47.1 | 41.2 |
| a town in fog at night | 22.8 | 22.8 to 22.7 | 22.7 |
| a cave | 32.1 | 32.0 to 32.4 | 33.0 |
| a boulder by day | 72.4 | 72.4 to 72.1 | 72.1 |

- **No stop opens from the dark and none flashes**: every first frame stands within 3% of the frames a second and a
  half on, but the yurt's.
- **The yurt's 14% is its lanterns' flicker**, and no cut's: flown again and read every tenth frame for four
  seconds, it runs between 40.2 and 45.5 over some 120 frames, a cut's first frame at 41.6 among them, and the
  guild's hall between 20.5 and 22.0.

## The frame that is not shown

The first frame traced in a new place, whose trace read the exposure of the place before, against the frame after
it:

| from a day into | the frame not shown | the frame after |
|---|---|---|
| the guild's hall | 24.2, 23.6 | 21.9, 21.5 |
| the yurt | 43.1, 48.4 | 41.6, 47.0 |
| a town by day, from a room | 88.1, 88.2 | 88.5, 88.5 |

A room entered from a day is 3% to 10% brighter in the mean on that frame, its glows shown at the day's exposure;
a mean reads a flame's few pixels faintly, so the picture differs by more than the figure. Into a day the two
frames agree.

## What this does not hold

A stop of the harness and no door of the game's, whose loading screen stands over the frame not shown; the desk
alone; and a mean over the picture, which says nothing of where in it a frame differs.
