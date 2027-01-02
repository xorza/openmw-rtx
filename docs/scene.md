# The scene

What the ray tracer knows of the world: the core's scene, the ring of cells past the loaded ones, and what a frame is
told of the sky, the air and the water.

*(user)* marks a decision the user made.

## The core's scene

- **`Rtx::SceneDesc` is everything a backend needs of a world.** It appends and deduplicates, and a slot is never
  renumbered. `Rtx::SceneExtractor` mirrors an OSG subtree into it, its identity maps living across walks, so a still
  frame costs what moved.
- **The scene's space begins at the corner of the cell grid nearest the eye** *(user)* (`Rtx::SceneOrigin::nearest`,
  GitHub #98), so a float steps finely around the eye on any content
  (`.notes/research/2026-12-05-a-far-land-on-a-float-grid.md`). Refused: the eye itself, as Unity's HDRP and Unreal have
  it, which moves every top-level instance on every frame the eye does; doubles made of two floats, which a top-level
  structure cannot take.
- **A place in the world is a double wherever it is computed, moved or handed on**, upstream's physics and its scene
  node included (`.notes/UPSTREAM.md`, "Faults fixed"). Refused: the hand-over from the physics alone, which left a
  step's advance rounded to the grid.
- **A reference owns its place** (`MWWorld::RefData::getWorldPosition`), as large worlds in Unreal and Godot keep every
  transform in doubles, and its record's floats are narrowed from it.
- **A world position is `Measures::WorldPosition`, a point and no vector**, as `std::chrono::time_point` stands beside
  `duration`, so nothing narrows it unasked. Refused: a strong typedef that converts back; the movement solver's
  own arithmetic, rewritten against every merge; a second type for a place about a scene's origin, which is every float
  the device takes.
- **A row is laid about the corner nearest its own place** (`InstanceRecord::mAbout`), as Unreal's tile and offset, and
  the device takes the frame's corner off it (`toplevelpack.comp`), so a frame about another corner writes no row.
  Refused: every row about the frame's corner, a hitch where the corner moved.
- **What outlives a frame keeps its place in the world** (`Rtx::WorldTransform`).
- **A change of origin resets no history** (`FrameBefore::mEyeMotion`, `LampChanges`), and what is laid over the world,
  as the fog's field and the sea's tiles, is handed where the origin lies on it.
- **What the trace draws by is a placement's key, never its slot** (`MeshInstance::mKey`), as Cycles keys an object's
  random number by its name: slots follow the ring's thread, and two runs drew two pictures. Refused: the transform,
  which moves with an actor.
- **A vertex's normal and colour are packed for the device once** *(user)*: an octahedral normal with a "present" bit,
  the colour in half floats. Refused: `SNORM` normals with no "none"; `UNORM` colours that clamp.
- **The tables a world fills and empties cell by cell are steady maps** (`SteadyMap`), never rehashed on a frame.
  Refused: Boost's open-addressing maps, which rehash a table short of its room; a node map, an allocation an insert; a
  dependency for it *(user)*.
- **A mesh's runs stand where they were placed** (`RunAllocator`).

## The cell ring

`mirror/cells/` stands the world past the loaded cells, which rays reach: the ground, the statics as instances of their
templates, the lamps. A reader thread prepares cells and the frame adopts them.

- **The ring's files stand by the thread that owns them, in the order they include each other**: `templates/`, what any
  thread reads of a model; `cells/read/`, the reader's; `cells/supply/`, the hand-over; `cells/`, the frame's.
- **One table between the frame and the cell reader, a record a cell** (`Rtx::CellTable`), each read a stage under one
  monitor; the thread is `CellSupply`'s and the policy `CellStreamer`'s.
- **The ring adopts one cell a frame, and a flight faster than that keeps up with leaves the far rim behind**, counted
  (`AdoptionBacklog`, `.notes/research/2026-12-01-ring-adoption-at-speed.md`). Refused: a second cell on a frame that is
  behind, the batch behind a threshold.
- **No read waits outside a band, and a settled walk waits for the nearest read any band lacks** *(user)*
  (`CellTable::retarget`, `findOwed`), so the cell a settled frame adopts never follows the reader's clock
  (`.notes/research/2026-12-06-a-settled-walk-waits-for-every-band.md`).
- **What the frame gives back is appended into room the reader made when it lent it** (`CellReturns::makeRoom`), so a
  publish allocates nothing under the lock.
- **The world is whole before a frame shows it** (`Renderer::standWhole`), at a door, a load and a crossing alike: what
  the game stands for itself is waited for under covered frames, and the rest streams in behind. Refused: holding the
  whole reach; holding nothing, which drew the player's own cell in stand-ins; a timed hold.
- **What the game preloads is asked ahead** *(user)* (`MaterialsAhead`): the preloader tells the renderer each model it
  loaded (`.notes/research/2026-12-02-crossing-holds-for-what-the-game-inserts.md`). Refused: the textures known first
  as the game inserts a cell's objects, which held the handheld's frame; the cell reader resolving those objects, the
  game's rule written twice.
- **A flipbook's every frame stands with its material** (`MaterialTable::setFrames`), at a slot and a file a frame
  (`.notes/research/2026-12-04-flipbook-frames-arrive-as-shown.md`,
  `.notes/research/2026-12-04-glow-sheets-and-flipbooks-at-rest.md`,
  `.notes/research/2026-12-04-flipbook-frames-and-the-preparation.md`). Refused: each frame met as the flipbook turns to
  it, which drew the stand-in; the last frame held until the next stands.
- **What is counted as missing or coarse is what is shown** (`isShown`). Refused: every demanded tier counted, under
  which a crossing waited for what no frame shows (`.notes/research/2026-12-02-arena-deadlocks-at-the-cap.md`).
- **Ahead by upstream's predictions, hidden until in reach** (`Rtx::PredictedBands`), and a target keeps the two centres
  nearest the eye *(user)* (`CellTarget::sCentresMost`).
- **The bands follow the eye once it moved an eighth of a cell over the ground** (`CellStreamer::sFollowShare`,
  `.notes/research/2026-12-01-ring-retarget.md`).
- **A cell's ground is held `Shown` inside the drawn reach, `Hidden` in a band past it and `Kept` past every band, and
  indoors the land rests.** Refused: the ring's whole hold live beside a room nothing of it is drawn in.
- **The ring is collected inside the world's walk, the walk told its frame at the call** (`WalkTold`), so the walk names
  no ring.
- **A billboard the ring stands turns to the walk's eye on every walk** (`Rtx::facingEye`).
- **A held cell keeps one row a reference** (`HeldReference`), and **a placement keeps its transform** *(user)*,
  composed once where its cell is adopted (`.notes/research/2026-12-06-composing-a-placement-at-the-stand.md`). Refused:
  a copy of the row on every placement of every part; composing at the stand.
- **Refused in the ring, each measured first** (`.notes/research/2026-12-01-ring-retarget.md`): a held row's trim; cells
  let go a few a frame; a model's packed streams given back once adopted; rooms sized from the reach; a cache of what no
  cell holds.

## The world a frame is told

`world/`: a `WorldReading` becomes the frame's sun, moons, sky, clouds, fog and water.

- **A weather's air is measured over its record's share of the reach** *(user)* (`distantFogRamp`, GitHub #89), as MGE
  XE scales a distant fog, and runs as far as the world is built *(user)*. Refused: the record's depth over the whole
  reach, an ash storm let through; the ring drawn in with the weather (`.notes/research/2026-12-02-a-storms-air.md`).
- **A lamp with no body is not seen in the air** *(user)* (`Shaders::lightSeenInAir`, GitHub #92), as Unreal takes a
  fill light out of its volumetric fog. Refused: such a lamp out of the air's field whole, which darkened a cave's
  crystal; every lamp out of the air (`.notes/research/2026-12-04-lamps-with-no-body-in-the-air.md`).
- **A Light spell's shadows open to its bearer's size** *(user)* (`Rtx::makeSpellLight`, GitHub #117): its falloff keeps
  the source its radius asks for. Refused: one smaller source for both, far too bright at the bearer's feet.
- **A lamp's shadows open to what glows in its model** *(user)* (`SceneUtil::glowRadiusOf`), and never wider than its
  record's radius allows. Refused: one cap for every lamp, which sharpens a brazier to a lantern's edge.
- **A night's cloud deck carries the content's own paint over its light** *(user)* (`Rtx::nightCloudGlow`, GitHub #118).
  Refused: a deck that passes more light, which changes the day and shows no shape without a moon.
- **A constellation or a nebula lies by its mesh's texture coordinates** (`Rtx::readNightSky`), on one of two planes.
  Refused: the mesh's triangles on the device, for sheets these fit closely.
