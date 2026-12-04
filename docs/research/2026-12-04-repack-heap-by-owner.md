# The Repack tour's heap by owner — 2026-12-04

What the process's heap holds over a tour of the Fullrest Repack, after
`2026-12-03-navigator-tiles-and-the-budget.md` left the handheld's tour ending at 8.2 GiB of anonymous memory with
1.2 GiB of its heap free. At `0682e93620`, release build. The profiles are the desk's, a high-end NVIDIA laptop GPU
and 64 GB, by heaptrack 1.5.0 in a cgroup capped at 28 GiB; a stack's bytes go to the owner of the frame nearest
the allocation, at the run's peak, which stood at its end (the anonymous memory rose at every stop). The handheld's
figures are its tour's records at `95498776aa`, 16 GB of unified memory.

## The handheld's tour, a stop

MiB. "Outside" is the heap in use less what the caches state they hold.

| stop | anonymous | heap in use | heap free | caches state | outside | cell stores loaded |
|---|---:|---:|---:|---:|---:|---:|
| 1, land | 2,611 | 2,643 | 32 | 423 | 2,220 | 7,251 |
| 30, land | 5,806 | 5,718 | 104 | 1,928 | 3,790 | 9,135 |
| 55, the last land | 7,513 | 6,972 | 564 | 2,403 | 4,569 | 11,197 |
| 100, a room | 8,002 | 6,816 | 1,212 | 2,087 | 4,728 | 11,203 |
| 155, closing | 8,244 | 7,071 | 1,198 | 2,209 | 4,862 | 11,207 |

With the navigator off the same tour ends at 4,841 MiB outside and 85 MiB free: what stands outside the caches is
not the navigator's, and the free memory is. At the end one arena of four holds 1,120 MiB free of 1,806 taken, the
other three 28, 27 and 24 MiB.

## The first stop

A tour's first leg alone, peak heap by owner, MiB. The caches stated 417.4 MiB of the Repack's, under a budget of
512, and 109.6 of vanilla's; neither had evicted an entry.

| owner | Repack | vanilla |
|---|---:|---:|
| the rooms the tour's map loaded (`readWorldMap`) | 1,038 | 134 |
| ray tracer, host side | 542 | 331 |
| models: NIF files, templates, animation | 487 | 140 |
| content records | 366 | 61 |
| files and archives | 80 | 11 |
| images | 72 | 11 |
| physics | 70 | 14 |
| interface | 54 | 14 |
| the Vulkan loader and driver | 46 | 46 |
| the rest | 142 | 67 |
| in all | 2,897 | 829 |

The map asks `World::findInteriorPosition` a place to stand in every room a door leads into; each ask loads the
room's references, and the game has no path that unloads a cell store. 7,251 cell stores stand loaded at the
Repack's first stop and 1,829 at vanilla's; the map reads in 2.0 s on the desk and 4.1 s on the handheld. No
room of the three contents was left without a place.

With the place asked of the rooms a plan visits alone, at the same commit with that change: the three contents'
plans are the plans before it line for line, the Repack's first stop stands 330 cell stores loaded and 1,939 MiB of
anonymous memory, and three rooms flown (`Sud`, `Vivec, Guild of Mages`, `Kogoruhn, Nabith Waterway`) show the hit
rates of the tour before, 66.12, 51.8 and 100%. The map reads in 0.80 s on the desk.

## What the land adds

All 55 land legs with the caches held to 512 MiB (`--cache-budget 512`), less the first leg alone under the same
cap. The heap's peak rose from 2,897 to 5,423 MiB, 2,526 MiB, beside the handheld's 2,349 outside its caches over
the same legs; cell stores loaded rose from 7,251 to 11,197.

| what grew | MiB | of it |
|---|---:|---|
| ray tracer, host side | 786 | the cell placer's rows 509 (131 to 640), the ring's asks 41, placement and scene tables 94, packed streams 47, pooled buffers 45 |
| cell stores | 679 | references loaded 437, the pointer registry 100, merged references 55, containers and creatures' data 54 |
| models | 409 | keys read from NIF and `.kf` files 200, templates 110 through the cell preloader |
| scripts and Lua | 386 | local scripts made as an object enters the scene 165, their containers 101, packages 70 |
| physics | 131 | Bullet's trees and triangle meshes |
| mechanics and the rest | 135 | |

- The cell placer held 640 MiB at the end with 18,071 placements held by the ring, and 131 MiB at the first stop
  with 41,480; the most a stop held was 397,142, at leg 36. A cell let go leaves its row spare with its vectors
  (`CellRows`).
- The caches stated 508.3 MiB at the end of this flight and 420.3 at its first stop, 88 MiB of the models' and
  physics' 540: the rest is what they hold past their count and what the scene held of entries they had evicted.

## What a cache states and what it holds

At the first stop, nothing evicted yet: what each cache states in the log's line after the stop, and the heap
allocated under its loads at the leg's peak, MiB. The Repack's peak stood within half a second of that line;
vanilla's half a second before it, with its last models still loading.

| cache | Repack: stated, held | | vanilla: stated, held | |
|---|---:|---:|---:|---:|
| keyframes | 16.9 | 75.7 | 7.4 | 27.9 |
| collision shapes | 26.9 | 57.4 | 2.8 | 5.3 |
| scene templates | 185.6 | 277.5 | 42.3 | 66.7 |
| NIF files | 143.9 | 175.1 | 37.3 | 48.5 |
| together | 373.3 | 585.7 | 89.8 | 148.4 |

The images are left out. The heap under the image manager's loads is two caches', the images' and the model
headers' under a budget of their own, and an image's texels are let go once the device has them, so the line and
the peak are not of one thing.

- A keyframe entry states its `.kf` file's bytes. 74.0 of the Repack's 75.7 MiB are the keys (`Nif::KeyMapT`): a key
  holds a value and two tangents whatever its interpolation, and a rotation's are `osg::Quat`s of doubles, 104
  bytes in memory for 20 of the file; a translation's 40 for 16.
- A shape states its triangle meshes' vertices and indices, 27.1 MiB held; the trees Bullet builds over them are
  23.3 MiB more.
- A template states its geometry's arrays and what the ray tracer derived; the nodes, state and user data are not in it.
- The handheld's tour ends with keyframes stated at 120.4 MiB, shapes 308.6, templates 901.6 and NIF files 717.7,
  2,048 MiB. At the first stop's ratios that is some 3.4 GiB held, 1.4 GiB the budget does not see; the ratios of
  a whole tour were not measured.

## The counts made right

The same legs with each entry counted by `resource/entrybytes.hpp`: a `.kf` file by the key lists its controllers
took, at their capacity, and by its controllers, a shape with Bullet's tree by Bullet's own count and its shape objects, a NIF file with its
records' blocks, a template with the blocks of its nodes, drawables, arrays, buffer objects, callbacks and user
objects and with a skinned drawable's bones and influences. A block is what the allocator states of it
(`Platform::blockBytes`).

| cache | Repack: stated, held | | vanilla: stated, held | |
|---|---:|---:|---:|---:|
| keyframes | 74.9 | 75.7 | 32.5 | 27.9 |
| collision shapes | 55.5 | 57.4 | 6.0 | 5.3 |
| scene templates | 227.3 | 278.0 | 56.0 | 66.7 |
| NIF files | 172.5 | 175.1 | 49.0 | 48.5 |
| together | 530.2 | 586.3 | 143.5 | 148.4 |

- The caches state 90% of what their loads hold on the Repack where they stated 64%.
- Vanilla's statements pass its heap because they are later than its peak: a run that printed each keyframe load
  placed 4.8 MiB of them after the stop began, and no key list of the 23 files was dropped with its file.
- Of the 50.7 MiB a Repack template still does not state: 21.3 are the two copies of its source's vertices,
  normals and tangents a skinned drawable makes to write its pose into (`RigGeometry::setSourceGeometry`), which
  no interface reads and the ray tracer does not use, posing from the source and the influences; 11 are the lists
  OpenSceneGraph keeps a graphics context each in every drawable, buffer object and texture; 5 are state sets,
  which templates share; 2.6 are particles; and some 10 are the mesh reader's scratch on the loaders' threads,
  under a load's stack and no entry's.

## What a template held and did not state

The three items of the last bullet above, by the same profiles, MiB: the Repack's first stop, its 55 land legs
with the caches held to 512 MiB, vanilla's first stop.

| under the templates' loads | Repack, first stop | Repack, land | vanilla |
|---|---:|---:|---:|
| a skinned drawable's two copies to pose into | 22.5 | 72.2 | 1.7 |
| a morphed drawable's | 0.65 | 2.2 | 0.07 |
| the lists a graphics context each | 14.4 | 35.6 | 5.3 |
| particles and their curves | 2.6 | 5.4 | 1.9 |
| key lists a NIF model's controllers share with its file | 2.6 | 15.0 | 0.2 |

- Live instances held 4.7, 1.2 and 0.5 MiB of skinned copies more, and 0.37, 0.64 and 0.27 of morphed.
- No profile of the nine installed has a model read through osgAnimation (a loose `.dae`, `.osgt`, `.osgb` or
  `.osg`; the same search finds the Repack's 48,547 loose NIF files).
- With `OSG_MAX_NUMBER_OF_GRAPHICS_CONTEXTS=1` the Repack's first leg holds 12.1 MiB less of its heap in use and
  with 0, 13.2; its checks pass and its frames stand, a run each.

With the copies made at the first cull, one graphics context stated, and the keys, the particles and their
operators in the template's count (`Resource::HeldBytes`), the same first legs:

| cache | Repack: stated, held | | vanilla: stated, held | |
|---|---:|---:|---:|---:|
| keyframes | 75.0 | 75.8 | 32.5 | 27.9 |
| collision shapes | 55.5 | 57.4 | 6.0 | 5.3 |
| scene templates | 232.4 | 242.3 | 58.0 | 60.1 |
| NIF files | 172.5 | 175.1 | 49.0 | 48.5 |
| together | 535.4 | 550.5 | 145.5 | 141.8 |

- A Repack template's load holds 35.7 MiB less and states 5.1 more, 96% of it where it stated 82%; the caches
  together state 97%. No copy to pose into is made over the leg, and the lists a context each come to 0.4 MiB.
- Flown without the profiler, the leg ends at 1,942.3 MiB of heap in use where it ended at 1,979.4, and at
  1,893.0 MiB of anonymous memory for 1,936.7; its eleven checks pass and its hit rate stands at 79.48%.
- What a template's load still holds past its count is the loaders' scratch (the mesh reader's, 5 MiB) and state
  sets, which templates share.

## What an entry holds past its count

The first leg again at `e458b78739`, one flight: KiB at the heap's peak, by the line that allocated them.

| held and not stated | keyframe entries | templates |
|---|---:|---:|
| text keys: a `std::multimap` node a key, a `std::set` node a group, and their text | 511.1 | 37.7 |
| the nodes of an entry's map of controllers by name | 115.7 | |
| a controller's function and source, a `std::make_shared` each (`setupController`) | 73.7 | 45.9 |
| a keyframe controller's time, a `std::make_shared<float>` | 36.8 | 9.1 |
| an emitter's placer, shooter and counter | | 43.5 |
| the three curves of an emitter's own particle (`osgParticle::Emitter`) | | 30.2 |
| `NifOsg::UVController`'s set of texture units, the instances' copies among them | | 4.5 |
| the names of a template's nodes and drawables past what a string holds in itself | | 424.4 |
| together | 737.3 | 595.3 |

- 1.30 MiB of the 550.5 the caches' loads held: 0.72 of the keyframes' 75.8 and 0.58 of the templates' 242.3.
- The names are 285.7 KiB the NIF loader set and 138.7 the optimizer gave the nodes it merged, a name of sixteen
  characters or more its own block. A state set's uniforms' names, 55.0 KiB, are the state sets', which templates
  share. The leg loaded no osgAnimation controller, whose emulated animations' names are strings of the same kind.
- Blocks made under a call that links two objects of a template, the lists inside them among them and not stated:
  544.5 KiB under `osg::Node::addParent`, 111.1 more under `osg::Group::addChild`, and 1,636.3 under
  `osg::Geometry::addPrimitiveSet`, the element buffer objects made there, which are counted, among them.
- The 143 emitters' own blocks, 164.2 KiB, are in the count; the 0.2 MiB first written for their parts was the
  blocks and the parts together.
- A key list's count is its object and its keys (`NifOsg::ValueInterpolator::getKeyBytes`), not the block
  `std::make_shared` made the object in, two words and the rounding more a list; not measured.
- No count can ask the allocator of these: a tree's node and an object `std::make_shared` made are reached only
  by a pointer into their blocks. A container of the same kind whose allocator asks the heap what each of its
  blocks took (`malloc_usable_size`) states a node of `std::set<std::uint32_t>` at 40 bytes and of
  `std::multimap<float, std::string>` at 72 under libstdc++ 15, the blocks of the real containers' nodes, found
  there through libstdc++'s layout, and what the library asks for each: 40 and 72 bytes. A set of strings asks 64
  for a block of 72.
- A block of one request is not always one size: glibc gives a free chunk whole where a split would leave less
  than its smallest chunk, sixteen bytes more (`PlatformHeapTest.aBlockStatesWhatTheAllocatorGaveIt` met one, 4,120
  bytes for 4,096 asked).

## The run under heaptrack

- heaptrack holds a thread that allocates at its write to the interpreter's pipe. The start's stretch between the
  preparation's end under the start screen and the world's first frame took 21.0 s under it and 0.9 s without,
  17.5 s of it between two of the Lua scripts' language files, 7 ms apart without: past the 20 s of
  `crash hang seconds`, so the run left a hang report, the thread that draws found in `LineWriter::flush`.
- The run's exit code of 1 was the tour's: the Repack's known finding (`files/rtx/expected/mfr.cfg`), which the
  line did not name with `--expected=mfr`.
- `./omw heap` over the same leg, the hang watch off and the line naming `--expected=mfr`: exit code 0, no report,
  the start as long.

## The handheld's tour with the heap in one arena

`GLIBC_TUNABLES=glibc.malloc.arena_max=1:glibc.malloc.mmap_threshold=1048576`, one flight, against the four arenas'
flight at `95498776aa`; the navigator's code is the same in both.

| | four arenas | one arena |
|---|---:|---:|
| anonymous memory at the end, MiB | 8,244 | 7,952 |
| the heap's free memory at the end, at its most | 1,198, 1,296 | 887, 1,007 |
| not resident at its most | 1,865 | 2,192 |
| swapped out, in | 2,192, 766 | 2,619, 590 |
| stalled on storage, on memory, s | 62.5, 6.4 | 69.8, 10.3 |
| storage read, MiB | 13,493 | 14,969 |
| land: median, p99 ms | 27.06, 100.25 | 27.07, 99.73 |
| rooms: median, p99, worst ms | 16.00, 21.51, 147.2 | 17.25, 22.80, 378.5 |
| the tiles at stop 50, 100 and the end, MiB | 1,207, 163, 130 | 1,329, 140, 114 |

One arena frees 0.3 GiB less and gives nothing for it: the free memory is not held apart from the threads that
could take it. It is what the tiles took by the last land leg, 1.2 to 1.3 GiB under a budget then full, and gave
back as the budget fell, in blocks of a tile's 2.7 KiB among allocations that live on; over the rooms the process
grows by 0.3 GiB outside its caches and every model the tour asks is held, so nothing takes it again.

## The handheld's tour with both changes

One flight of the whole tour with the rooms asked as visited and the entries counted, the working tree after
`eee6357be0`, against the flight at `95498776aa` above. MiB.

| stop | anonymous | heap in use | heap free | caches state | outside | cell stores loaded |
|---|---:|---:|---:|---:|---:|---:|
| 1, land | 1,790 | 1,816 | 31 | 580 | 1,236 | 330 |
| 30, land | 5,190 | 5,108 | 102 | 2,602 | 2,506 | 4,071 |
| 55, the last land | 7,053 | 7,033 | 49 | 3,843 | 3,190 | 7,229 |
| 100, a room | 7,648 | 6,918 | 762 | 3,665 | 3,253 | 7,311 |
| 155, closing | 7,898 | 6,885 | 1,045 | 3,596 | 3,289 | 7,403 |

| | before | with both |
|---|---:|---:|
| anonymous memory at the end | 8,244 | 7,897 |
| not resident at its most | 1,865 | 1,406 |
| swapped out, in | 2,192, 766 | 1,675, 483 |
| stalled on storage, on memory, s | 62.5, 6.4 | 67.3, 9.8 |
| storage read | 13,493 | 14,287 |
| major faults | 154,474 | 120,261 |
| models stated at the end, loaded again | 2,048, 0 | 3,187, 0 |
| the tiles at the end | 130 | 378 |
| the budget at its least | 2,094 | 3,647 |
| land: median, p99 ms | 27.06, 100.25 | 26.86, 101.27 |
| rooms: median, p99, worst ms | 16.00, 21.51, 147.2 | 15.81, 22.15, 143.1 |

- The first stop stands 0.8 GiB smaller and the end 0.35: the land loads 6,899 cell stores where it loaded 3,946
  after the map's 7,251, so some 2,950 of the rooms the map had loaded are loaded by the game itself along the
  land, and the tiles keep 248 MiB more under a budget with room.
- The caches state 3,596 MiB of 6,885 in use at the end where they stated 2,209 of 7,071, and every model the tour
  asks is still held.
- A quarter less is swapped out; the stalls are no shorter and the frames stand where they stood, a flight each.
