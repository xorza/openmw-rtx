# Crossing holds for what the game inserts — 2026-12-02

Why the worst frame of the handheld's PBR tour fell on leg 10 in eight flights of nine, 173 to 320 ms, and what
asking a cell's textures ahead of it does. Release builds, `tour --every=1 --expected=pbr --legs=10` on the PBR
replacers' profile: on the handheld through `omw remote`, and on the desk's high-end NVIDIA laptop GPU. The desk's
flight was recorded under `perf` at 5999 samples a second, and a temporary log in `RtxRenderer::standWhole` said what
each crossing's hold lacked at its first covered frame.

## Where a crossing's time goes

The hitch is a cell crossing, the same one in every flight, on both machines: the findings read "the game loading 3
cells" at one game time. In the handheld's 320 ms frame `update` was 249 ms, and the crossing's hold 220 ms of it.

On the desk, over the leg's crossings, the samples under `MWWorld::Scene::update` came to 448 ms:

| | ms | share |
|---|---|---|
| the game's change of cells, `Scene::changeCellGrid` | 240 | 54% |
| of it, loading the cells, `Scene::loadCell` | 153 | 34% |
| of it, unloading, `Scene::unloadCell` | 43 | 10% |
| the renderer's hold, `RtxRenderer::standWhole` | 207 | 46% |
| of it, the walks, `WorldMirror::mirror` | 105 | 23% |
| of it, the hand-overs | 94 | 21% |

## What the holds wait for

- **Textures alone**: no cell and no mesh was lacking at the first covered frame of any of the ten longest holds, on
  either machine.
- **The longest lacked 170 texture files, all of what is near**: 60 of weapons, 39 of armour, 37 of items, the rest
  of containers, creatures and their wood and wicker, each file with its PBR companion maps. The objects the game
  inserts as a cell joins its active grid, whose textures the renderer first hears of then. 26 ms held on the desk,
  90 ms on the handheld flown alone, 220 ms inside a flight of twelve legs.
- **A tour holds for more than the game does**: the whole drawn reach, where the game holds what is near. On the
  handheld a crossing with nothing near lacking was still held 28 ms at the median, for a hand-over that did more
  than place. Of the leg's 37 crossings 15 lacked something near, 478 ms of the 1149 ms held.
- **The game's preloader is a second ahead**: it predicts the eye one second on (`prediction time`), so at the
  tour's 12000 units a second it loads a cell's models about a second before the crossing.

## Asked ahead: the leg flown alone

The game's preloader tells the renderer each model it loads, and the renderer holds its textures hidden. Asked at
the finest footprint, as the walk asks what it places, and asked at the coarsest, so each stands at its floor. One
flight each.

| the handheld | before | asked at the finest | at the floor |
|---|---|---|---|
| worst frame, ms | 184 | 166 | 124 |
| crossings that lacked something near, and ms held for it | 15, 478 | 5, 124 | 5, 130 to 139 |
| the longest `update` hitch, ms | 158 | 98 | 100 |
| measured frames a mesh stood nothing | 32 | 177 | 4 |
| textures below their want | 0 | 55 | 0 |
| content held at the most, MiB | 5056 | 5181 | 5056 |
| drains given up | 6 | 13 | 2 to 5 |
| textures raised a level in view | 265 | — | 1306 to 1308 |

| the desk | before | at the floor |
|---|---|---|
| worst frame, ms | 54 | 37 |
| ms held for what is near | 76 | 8 to 14 |
| textures raised a level in view | 234 | 1251 to 1314 |

- **At the finest, what is shown stands late under the cap**: the textures of every cell the game preloaded, whole,
  were asked beside what is drawn.
- **At the floor the hold goes and nothing else moves**, but for the textures raised in view, some thousand more a
  leg: the cell's objects stand at their floor as they arrive, a cell away or more, and sharpen as the walk asks.
- **What is left near**: the longest hold of the five waited 34 ms for 6 images on their way.
- **Counted with what is hidden, the stand-ins rose** from 69 at the most to 485 on a leg that drew 45: a texture
  asked ahead stands nothing in nobody's sight. Missing is now counted over what is shown.

## Asked ahead at the floor: the twelve legs

Legs 1 to 12 on the handheld, three flights before (the flights the slabs by class were measured with) and three
after, 417 crossings a flight, and one flight each way on the desk under a budget held to the handheld's.

| the handheld, a flight | before | after |
|---|---|---|
| faults | 0 | 0 |
| worst frame, ms | 226 to 320 | 177 to 199 |
| the longest `update` hitch, ms | 226 to 320 | 172 to 185 |
| crossings that lacked something near, and ms held for it | — | 13 to 14, 268 to 288, the longest 35 |
| ms the crossings were held in all | 10773 to 11034 | 10423 to 10575 |
| textures raised a level in view | 4225 to 4254 | 12907 to 12994 |
| bytes copied, MiB | 571 to 577 | 361 to 367 |
| drains given up | 39 to 51 | 13 to 25 |
| the legs' p99 median, ms | 93.1 to 94.1 | 93.5 to 94.5 |
| the frame's median, ms | 28.63 to 28.73 | 28.53 to 28.66 |

- **The worst frame of a flight is some 80 ms shorter**, and no longer leg 10's crossing alone.
- **A tour's crossings are held as long as before**, ten seconds a flight: for a hand-over that did more than place,
  which a tour waits for and the game does not. What the game's own rule holds for is 0.3 s of it, at 14 crossings
  of 417.
- **Three times the textures sharpen in view**, 12900 a flight against 4250.
- **The p99 does not move**: a crossing's frame is still the game's own load and the tour's wait.
- **Not to be read across the change**: the measured frames a mesh stood nothing, 564 to 577 before and 16 to 21
  after, and those a stand-in drew, 1336 to 1395 and 164 to 195. Before, both counted what is held hidden.
- **The desk's worst hitch is the game's own load**: 69 ms before and 70 after, 25 ms held for what is near over 413
  crossings.
- **What the arena held in no slot at its fullest**, the figure a leg's record now carries: 545 to 1522 MiB a leg
  on the handheld, of 5120 held.
