# The Repack tour's heap by owner — 2026-12-04

What the process's heap holds over a tour of the Fullrest Repack, and what the caches' counts leave out of it. The
profiles are the desk's at `0682e93620`, by heaptrack 1.5.0 under a memory cap, a stack's bytes going to the owner of
the frame nearest the allocation, at the run's peak. The handheld's figures are its tours' records. MiB throughout.

## The handheld's tour, before and after

Before is `95498776aa`; after has the rooms asked as they are visited and the entries counted right, the two changes
this note led to. One flight each.

| | before | after |
|---|---:|---:|
| cell stores loaded at the first stop, at the end | 7,251, 11,207 | 330, 7,403 |
| anonymous memory at the first stop, at the end | 2,611, 8,244 | 1,790, 7,897 |
| the heap in use at the end, of it stated by the caches | 7,071, 2,209 | 6,885, 3,596 |
| the heap's free memory at the end | 1,198 | 1,045 |
| models held at the end, loaded again | 2,048, 0 | 3,187, 0 |
| swapped out, in | 2,192, 766 | 1,675, 483 |
| land: median, p99 ms | 27.06, 100.25 | 26.86, 101.27 |
| rooms: median, p99 ms | 16.00, 21.51 | 15.81, 22.15 |

A quarter less is swapped out. The stalls are no shorter and the frames stand where they stood.

## The first stop

The peak heap of a tour's first leg alone, on the desk:

| owner | Repack | vanilla |
|---|---:|---:|
| the rooms the tour's map loaded | 1,038 | 134 |
| ray tracer, host side | 542 | 331 |
| models: NIF files, templates, animation | 487 | 140 |
| content records | 366 | 61 |
| everything else | 464 | 163 |
| in all | 2,897 | 829 |

**The tour's map loaded every room a door leads into** to ask it for a place to stand, and the game never unloads a cell
store. Asked of the visited rooms alone, the plans are the same line for line and the map reads in 0.80 s for 2.0.

## What the land adds

Over all 55 land legs, the caches held to 512 MiB, the peak rose by 2,526:

| what grew | MiB | most of it |
|---|---:|---|
| ray tracer, host side | 786 | the cell placer's rows, 509: a cell let go leaves its row spare with its vectors (`CellRows`) |
| cell stores | 679 | the references loaded, 437; the pointer registry, 100 |
| models | 409 | keys read from NIF and `.kf` files, 200; templates, 110 |
| scripts and Lua | 386 | local scripts made as an object enters the scene, 165 |
| physics, mechanics and the rest | 266 | Bullet's trees and meshes, 131 |

## What a cache stated and what it held

The Repack's first stop. "Counted right" is each entry counted by `resource/entrybytes.hpp`, a block as the allocator
states it; "last" adds the copies to pose into made at the first cull, one graphics context, and the keys and particles
in a template's count.

| cache | as it was: stated, held | counted right: stated, held | last: stated, held |
|---|---|---|---|
| keyframes | 16.9, 75.7 | 74.9, 75.7 | 75.0, 75.8 |
| collision shapes | 26.9, 57.4 | 55.5, 57.4 | 55.5, 57.4 |
| scene templates | 185.6, 277.5 | 227.3, 278.0 | 232.4, 242.3 |
| NIF files | 143.9, 175.1 | 172.5, 175.1 | 172.5, 175.1 |
| together | 373.3, 585.7 | 530.2, 586.3 | 535.4, 550.5 |

- **A keyframe entry stated its `.kf` file's bytes** for keys 4.5 times as large in memory: a rotation is 104 bytes for
  20 of the file.
- **A shape left out the trees Bullet builds**, 23.3 MiB, and **a template its nodes, state and user data**.
- **A skinned drawable made two copies of its source to pose into**, 22.5 MiB at the first stop and 72.2 over the land,
  which no template needs.
- **OpenSceneGraph's lists a graphics context each**, 32 long unless told, held 14.4 MiB; one context stated leaves 0.4.
- **What is still held past the count, 1.30 MiB**: text keys, the maps' nodes, names, and what `std::make_shared` made.
  Those are reached only by a pointer into their blocks, so no count can ask the allocator of them.

## One arena in place of four

`glibc.malloc.arena_max=1`, one flight: 0.3 GiB less free memory at the end, more swapped out (2,619 against 2,192) and
the rooms' median 17.25 ms against 16.00. **Refused**: the free memory is what the tiles gave back as the budget fell,
in blocks among allocations that live on, and not held apart by the arenas.

## The run under heaptrack

heaptrack holds every thread that allocates at its pipe. The start took 21.0 s where it takes 0.9, past the hang watch's
20, so `./omw heap` runs with the watch off.
