# Memory

What is held in main memory and on the device, and what gives way when either runs short
(`.notes/research/2026-11-15-content-reads-and-host-memory.md`).

*(user)* marks a decision the user made.

## The caches' budget

- **What is read from files is kept by a byte budget, least recently used first** (`Resource::CacheBudget`), across
  every cache; an entry anything holds stays. Refused: a longer expiry, still unbounded; a fixed share a cache, wrong
  for some content. What the game builds from memory keeps upstream's timer.
- **A manager kept by time is given no file system** (`Resource::GenericResourceManager`), so what reads one stands under
  the budget by its type. The land, the materials, the SpeedTree and FaceGen files and the blending rules were kept by
  time, and a tour read the land's records from `Morrowind.esm` at ten times the file's size
  (`.notes/research/2027-01-02-land-read-once.md`).
- **The world owns one cache of the land, and all of the game reads through it** (`MWWorld::LandManager`): the terrain,
  physics, the preloader, the navigation mesh's preparation and Lua. The preparation read a land up to nine times, once
  for each place beside it, and Lua kept what it read in the record for good, outside the budget. So a record holds no
  land it read later. Refused: a cache of the renderer's, which the preparation runs before.
- **The budget is derived every second**, by one sampler of the system's memory (`Resource::MemoryArbiter`) that also
  bounds the device's on a unified device, with no setting.
- **What the system leaves the process is less what of the process is in swap** (`Platform::availableMemory`). Refused:
  `MemAvailable` alone, under which a budget grew by what it pushed out.
- **The heap's free memory is the caches' room** (`Platform::heapHeld`,
  `.notes/research/2026-11-18-device-memory-as-the-system-counts-it.md`), carried between two reads by the caches' own
  flows *(user)*, since a read holds every allocating thread (`.notes/research/2026-11-20-heap-report-read-time.md`).
  Refused: a trim on a timer.
- **Short of the reserve, the heap gives its free memory back** (`Resource::SystemSampler`), as systemd answers [memory
  pressure](https://systemd.io/PRESSURE/). An arena's free memory serves that arena alone: under a cap of 6 GiB the
  system ended the mod list with 1.5 GiB free on the heap, and with the trim the same tour ends holding 0.4
  (`.notes/research/2027-01-02-tours-under-memory-limits.md`). A trim takes 20 to 55 ms, and a thread that allocates
  from the arena being trimmed waits for it, so there is another only once 256 MiB more came free. Refused: 512 MiB,
  whose fewer trims held single frames up to 100 ms.
- **A read of the system's memory that failed is not a system that states none** (`Platform::MemoryUnread`): the last
  figure stands.
- **No insertion waits on an eviction's destructors**: an evicted value dies off the lock and off the frame. Refused:
  one mutex over the look, the eviction and the destruction, which a miss on the frame's thread waited out.
- **A cgroup's pages of files are room, active and inactive both**, as the kernel's `MemAvailable` counts them ([cgroup
  v2](https://docs.kernel.org/admin-guide/cgroup-v2.html)). Refused: `inactive_file` alone, which states what a
  container uses and not what it may take.
- **A large buffer never reaches an arena, and the arenas are four** (`Platform::tuneHeap`), so a large block is given
  back whole whichever thread frees it (`.notes/research/2026-11-17-handheld-allocator-tunables.md`). Refused: a second
  allocator.
- **One load a key in flight** (`BudgetedObjectCache::getOrLoad`), as Go's `singleflight`.
- **An archive is opened once and read by position** (`Platform::File::readAt`). Refused: a memory map, whose pages
  count against a handheld's memory.
- **A stream reads a request past its buffer straight into the caller's memory**, as libstdc++'s `basic_filebuf` does
  (`.notes/research/2026-12-01-model-reads.md`).
- **The navigator's tiles stand under the one budget and yield first** (`Nav::TileCache`, `Resource::EvictionTurn`),
  being a read away in the tile store (`.notes/research/2026-12-03-navigator-tiles-and-the-budget.md`). Refused: a cap
  of their own; one order by use with the models.
- **The navigator's tiles are kept a place at a time** (`Nav::TilePack`), as they are on the disk, so one read brings
  all that is asked next. A tile in use keeps its place's index and mesh buffer alive until the graph has its copy.
  The budget counts both allocations at capacity. Two places that share a tile each hold a copy. Giving the
  navigator a cache of its own would duplicate the eviction policy. Holding the pack in the graph would keep
  every place with even one active tile in memory.
- **A mesh's own copy of its tiles is outside the budget.** It holds the links to the tiles round it, so it is an
  instance, as a model in the scene is, and the tiles round the player bound it to 2 to 4 MB a size.
- **A kept tile is filed under the tile store's key**. Refused: upstream's key, a copy of the recast mesh and over half
  of what a tile kept.
- **A preload is a guess, skipped past the budget** (`CellPreloader`) and asked again later. Refused: waiting for room,
  which stalls the queue.

## A cell's references

**A cell stays, and its references come when asked for and go when nothing needs them** (`MWWorld::CellStore`). What
play changed has to last as long as the game. The references themselves are made from the content and that record, and
can be made again at any time. Upstream keeps every cell it ever asked anything of, which ends a long game on a small
machine (`.notes/research/2027-01-02-cells-let-go.md`).

- **Any access loads** (`CellStore::loaded`), so no caller can meet a cell that is not there, and looking a cell up
  costs nothing. A lookup took a flag for it before, and a door asked for its label built the cell behind it for good.
- **What is kept of a cell is what a save writes of it, by the same code** (`KeptReferences`). To let go and come back
  is to save and load one cell, and a save copies the cells that are not loaded.
- **Every loaded cell of the world is counted, and a fixed number may stand that nobody holds** (`LoadedCells`), as
  [Skyrim keeps a buffer of cells](https://ck.uesp.net/wiki/UGridsToLoad). Past it one goes a frame, the longest unused
  first. Refused: the caches' byte budget, which evicts on any thread and would make the number differ by machine, for
  what is made again from memory.
- **Who needs a cell holds it** (`CellHold`): the scene its active cells, the preloader what it preloaded, a sound that
  of the object it comes from. A cell whose object stands in another stays as long as that one, and two that hold a
  thing of each other's go together.
- **An object is kept past a frame as its number** (`SafePtr`), which finds it wherever it is and loads its cell. A
  `Ptr` into a cell nobody holds is good until the frame ends. Windows keep theirs, so nothing goes while one is open.
- **A script runs only in a cell that stands around the player** (`LocalScripts`), which the list is told and every
  addition is held to. Lua can put an object it made into a far cell, whose script upstream then ran there.
- **Rest and recharge reach a cell as it comes back** (`IdleTime`). A save brings up to date first what still has
  something to heal or to charge, and lets it go again.
- **What a save has no form for is kept as it was** (`CellStore::Kept::mWhole`): the changed objects of an ESM4 type,
  whatever cell they stand in, taken out of the cell and put back in their places. So only what play changed stays.
  Refused: a cell with such objects kept whole, which grew by every ESM4 cell met; a form of the fork's own in the save,
  which has to stay upstream's.
- **What the content decides of an object is no change of it** (`RefData::disableByContentFile`, `setContentData`), or
  every ESM4 object the content disables, and every person seen, would be kept.

## What an entry counts

The counting rules are the user's (`.notes/research/2026-12-04-repack-heap-by-owner.md`).

- **An entry's bytes are what it takes of the heap** (`resource/entrybytes.hpp`), each block as the allocator gave it,
  as Firefox's memory reporters ask; shared bytes are stated in the one cache that owns them. Refused: allocations
  counted around a load, which replaces the binary's `operator new`.
- **An object of an entry states what it holds past its own block** (`Resource::HeldBytes`), and what two objects share
  is stated once (`Resource::SeenBlocks`).
- **Left out**: the lists a template's nodes and drawables keep of each other, under a hundredth of it, and what
  `std::make_shared` made, whose block no system states from a pointer into it.
- **A skinned or a morphed drawable makes the geometries it poses into at its first cull** (`SceneUtil::RigGeometry`,
  `MorphGeometry`): a template, which nothing culls, copied its source twice for nothing.
- **OpenSceneGraph is told of one graphics context**, since every drawable, buffer object and texture keeps a list a
  context, 32 long unless told.

## Residency

What of the content stands on the device, decided in the core (`Rtx::Residency`) and carried out by the backend.

- **Residency plans every texture, and the device stands what it is told** *(user)* (`ResidencyDevice`): a texture rises
  to its want and comes down for the arena's cap, as Unreal's streamer does
  (`.notes/research/2026-11-20-memory-prices.md`). Refused: the backend choosing levels as its pools allowed, which
  refused for good at a full pool.
- **One residency policy for the content** *(user)*: textures and static meshes follow the plan, and content nothing
  names rests while it fits. No more of a table's rows rest than are held (`SceneDesc::boundResting`,
  `.notes/research/2026-11-20-handheld-rooms-resting.md`). Refused: a limit a kind; a byte limit beside the cap.
- **A raise and a lowering are held apart by two watermarks** *(user)* (`Rtx::ResidencyPlan`), as the kernel's reclaim
  is.
- **A want that fell lowers nothing while there is room** *(user)* (`ResidencyPlan::keepCache`), as Unreal and Unity
  keep such levels (`.notes/research/2026-12-04-textures-raised-again.md`). Refused: a level lowered with room to spare,
  which came back as a read and an upload.
- **A texture stands from the level its nearest user asks** *(user)*: no finer than the primary ray's cone resolves at
  that distance. A want that rises is taken at once and one that falls after a while (`Residency::sWantHold`). Refused:
  a scan of the placements each frame; a feedback pass, which measures what a derived bound states.
- **A texture slot is room the content never reaches, and not a budget** *(user)* (`TEXTURE_SLOTS`,
  `.notes/research/2026-11-24-texture-slots-by-reach.md`).
- **A lack belongs to the hand-over of one scene** (`SceneLack`), and a picture waits on its own scene's alone: a
  covered world waited on what the inventory doll lacked.
- **A sprite's light bake is planned as one with its source**.
- **Texels come from a feed, taken in the order asked** (`TextureFeed`, `TextureHands`), so two processes stand one
  image on one frame.
- **A made chain is handed over in a buffer of a bounded pool, read a segment at a time** (`BufferPool`), as
  DirectStorage reads into a bounded staging buffer.
- **A request is admitted with the room its texels take** *(user)* (`TextureHands::ask`, `BufferPool::reserve`): no
  thread waits on the pool, and a request with no room is asked again first (GitHub #77).
- **Residency walks every row a hand-over, and not the rows that moved**
  (`.notes/research/2026-12-01-room-after-the-land.md`). Refused: lists kept by change, for a walk that costs next to
  nothing.

## Device memory

- **Host writes are staged on every card**, as D3D12's upload heaps split it. Refused: writes mapped into video memory,
  whose window NVIDIA's Windows driver budgets at nought
  (`.notes/research/2026-11-09-host-written-window-on-windows.md`,
  `.notes/research/2026-11-10-host-writes-on-three-machines.md`); a transfer queue.
- **Setup work is a batch written into the device's staging ring**, riding the next submit, and **every staged write
  goes through `Uploads`**, which orders it behind the batch that carries it.
- **Device memory is made off the frame where it can be kept**: a buffer that grows with its batch doubles within its
  room (`grownWithin`), and a staging block past the kept size goes back only once idle, as jemalloc's dirty pages decay
  (`.notes/research/2026-11-17-longest-frames.md`).
- **Images used inside one stretch of the frame share memory** (`ImageArena`). Refused: a frame graph, whose other gains
  a fixed order does not use.
- **A texture's image and sampler stand apart, paired at each read**: AMD's Windows driver hung on a combined array
  (`.notes/research/2026-11-09-separate-samplers.md`).
- **No sparse residency**: sparse binding rounds every small texture up to 64 KiB pages, and its bind cost is erratic.
- **Refused in the device's memory**: trailing blocks given back; a view scene's texture array at its table's room; a
  growth owed by the heap its memory landed on; byte counts by the allocator's rounding; and by the user, textures
  shared across scenes, 16-bit indices, one bottom level per template
  (`.notes/research/2026-10-22-instances-per-placed-model.md`). **Not now**: a resting allocation's priority lowered,
  which RADV lacks (`VK_EXT_pageable_device_local_memory`).

## Content's memory

- **Content's device memory is one arena of chunks, cut into slabs by size class** *(user)* (`ContentArena`,
  `SlotLedger`), as memcached cuts its memory, the chunks made and freed on a thread of their own (`ChunkSupply`).
  Refused: pools a use, which starved one kind beside another's room; a take a texture, whose holes refused small takes
  (`.notes/research/2026-11-16-handheld-content-pool-fragmentation.md`).
- **The arena's cap keeps room for one essential growth** *(user)* (`OwedGrowth`): the budget less what the process
  holds outside the arena, the frame's gap, the largest growth an essential table owes and one chunk in transit
  (`.notes/research/2026-11-16-device-memory-budgets.md`). Refused: every owner's growth summed; no reserve.
- **The arena's blocks are counted whole**, and what the process holds outside them as the driver states it
  (`.notes/research/2026-11-18-device-memory-as-the-system-counts-it.md`).
- **What a frame cannot go without is essential and never refused**; content stands in the arena under the cap.
- **A refused block is the device stating its room** (`ArenaBlocks`): the plan is held to what the arena held, and the
  device asked again after a wait that doubles.
- **On a unified device the device and the caches split the system's memory** *(user)* (`SystemShare`): the device is
  held to what it holds and what the system leaves beside it, averaged over a minute; the caches yield to it, and
  content resting on the device keeps no host copy. Refused: the bound read each second; a fixed split; the kernel's
  pressure stall figures, which report a stall once it has happened.
- **A class's slab is the shortest power-of-two run of pieces that holds eight of its slots, a chunk at the most**
  *(user)* (`SlotLayout::slabPiecesFor`), as Linux's slab allocator sizes one, and **a piece is a mebibyte** *(user)*
  (`.notes/research/2026-12-02-what-the-arena-holds-in-no-slot.md`).
- **What gives memory back never waits on the cap** (`ArenaBlocks::RoomUse`), as the kernel opens its reserves to what
  frees memory.
- **An arena past its cap gives a free chunk back or drains one** (`ArenaBlocks::close`, `SlotLedger::drainFor`), a
  frame's copy share at a time, as VMA's defragmentation runs in passes. Refused: a new block to move into, which gives
  nothing back; a bias below every texture's want, as Unreal's `MipBias`.
- **A drain takes a slab whoever owns its slots, and a scene is handed over while it holds room up** *(user)*, with a
  bound on the wait (`Residency::sSceneWaitsMost`).
- **The geometry has one host copy, for one hand-over** (`MeshArrivals`), as Unity frees a mesh's system copy once
  uploaded.
- **A static mesh is the one its content is**, filed under a digest of its arrays. Refused: the drawable as the key,
  which matches only while its template lives.
- **A bottom level is built loose into its slot and copied tight into another once the device answers its size**
  (`BottomLevelStore`), as RTXMU does. Refused: storages of their own beside the arena.
- **The glossy lobe's images exist on every install** *(user)*, since a scan cannot see a map a model names in its own
  file.
