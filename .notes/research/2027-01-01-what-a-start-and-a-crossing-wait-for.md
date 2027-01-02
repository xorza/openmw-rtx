# What a start and a crossing wait for

Release build at `72dcc56d9e` with a timing probe that was not committed, on a high-end laptop, every store filled, one
run each. The large mod list is the Morrowind Fullrest Repack. The flights are the harness's tour: leg 11 at 1,500 units
a second, legs 11 and 12 of vanilla at 12,000, and every room. A room is entered by teleport there, so nothing of it was
preloaded.

## The window

From a played session's log, vanilla, straight into a save:

| seconds from launch | |
|---|---|
| 0.15 | the window is shown |
| 0.90 | the device and the upscaler stand |
| 0.95 | the loading screen can draw its first frame |

For those 0.8 s the window has no picture. On the Repack the first picture stands at about 1.0 s
(`2026-12-31-what-a-start-and-a-load-cost.md`).

## The bar

Every place of the bar, written as it moved:

| start | bars |
|---|---|
| into a save | one, 0 to 1 |
| into a new game, or a place of the harness | two: the start's closes at 1, the first cell's opens at 0 some 10 ms later |

Within one bar it never went back.

## A change of cells

Milliseconds of the main thread. "Game" is unloading and inserting cells, "renderer" its wait for what is near,
"navmesh" the wait for the tiles near the player.

| | changes | median | p90 | worst | game | renderer | navmesh |
|---|---|---|---|---|---|---|---|
| vanilla, crossings at 1,500 | 42 | 6.0 | 13.0 | 18.0 | 177 | 115 | 0 |
| vanilla, crossings at 12,000 | 89 | 6.3 | 11.4 | 16.2 | 361 | 222 | 0 |
| Repack, crossings at 1,500 | 25 | 12.6 | 28.9 | 36.2 | 223 | 137 | 0 |
| vanilla, rooms | 74 | 14.3 | 23.9 | 48.7 | 656 | 501 | 5 |
| Repack, rooms | 97 | 40.0 | 94.6 | 237.1 | 2,893 | 1,869 | 108 |

The last three columns are sums over the changes. The navmesh's 108 ms in the Repack's rooms is ten waits over 1 ms, the
longest 44.5.

- **No crossing waited for the navmesh.** What a crossing brings is a cell away, and the wait asks for five tiles round
  the player, about half a cell.
- **Reading stored tiles is the small part of the navigator's own work.** Over the Repack's rooms its thread spent
  763 ms gathering ground, 165 ms laying tiles into the mesh and 69 ms finding them in the store.

Where inserting a cell goes at a crossing, by sampling the Repack's leg (884 samples):

| | share |
|---|---|
| people | 26% |
| other objects' models | 25% |
| physics | 15% |
| telling the navigator | 15% |
| creatures | 9% |
| scripts and Lua | 9% |

## The navigation check

Its 1,316 changes of cells on vanilla took 7.2 s: 6.0 s the game's, 1.3 s the navmesh's and none the renderer's. Drawing
its frames through the null backend was about 3% of the main thread's samples.
