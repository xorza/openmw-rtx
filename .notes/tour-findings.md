# What the tours of 2026-12-03 leave to look into

Three contents on three machines at `54f89a32f1`; the figures are in
`docs/research/2026-12-03-tours-of-three-machines.md`. In the order proposed: what a player on the smallest machine
gains first, then what the desk gains, then the measuring itself. Each item says whose call it is. Nothing here is
decided, and nothing in `.notes/PERF.md`'s refusals or `docs/architecture.md`'s is asked again.

## In order

1. **A texture lowered with room to spare comes back as a read and an upload.** Of the PBR tour's 37.8 GiB of
   uploads 84% are for a level the texture had already stood at, 58 to 60% of the Repack's 28 GiB, while the desk's
   arena held 4.8 GiB under a cap of 13.1. A want that falls is taken after half a second whatever room there is
   (`Residency::sWantHold`), and the raise reads the file and uploads the chain again. The handheld pays it in
   storage: 19.4 GiB read from its drive over the PBR tour, 2.1 M file pages read back after reclaim, and its
   upload row at 2.61 ms on PBR's land against vanilla's 1.84.
   - Look into: a fallen want lowering only what the plan needs for room, the two watermarks of
     `Rtx::ResidencyPlan` deciding it as they decide a raise; what then happens when the cap falls on a full arena,
     as the handheld's did on the Repack (1,612 MiB under 3,138 held).
   - Read first: what Unreal's streamer does with a level nobody wants while its pool has room. Its
     `r.Streaming.DropMips` defaults to dropping none by a
     [third party's listing](https://indxzero.github.io/ue544cvarwiki/articles/r.streaming.dropmips) of the
     variable; the engine's source was not read.
   - Whose call: the user's. "A texture's level follows its want" and the half second are the user's decisions
     (`docs/architecture.md`); this reopens them on a figure they were taken without.
   - Held by: `bytesUploadedAgainInAll` a place, the process's read bytes, `./omw repeat`, and a walk at a
     player's pace, which no figure here is.

2. **The navigator's tiles take the caches' room and answer one ask in fourteen.** They are 69 to 71% of what the
   caches hold on every tour: 5,023 MiB of the desk's Repack, 480,303 tiles kept with 714 in use. On the handheld's
   Repack they held 2,225 MiB of 3,342 when the first model was loaded a second time, and 4,996 models, 4,378 scene
   templates and 4,339 collision shapes followed. Looked into since
   (`docs/research/2026-12-03-navigator-tiles-and-the-budget.md`):
   - A kept tile is 55 to 61% its key, a copy of the mesh it was made from; the tile store names the same tile by
     a digest of sixteen bytes.
   - A tile the cache does not hold is a 15 µs read of the store on the navigator's thread; a tile and a model go
     by the same stamp all the same, and every model of the tour fits the handheld's budget at its least.
   - With the navigator off the handheld's Repack tour loads no model again, ends 2.1 GiB smaller with 129 MiB of
     its heap free at the most against 1,929, reads 8.8 GiB from storage against 21.9, and stalls 43 s on storage
     against 108. Its frames hardly move: the land's p99 96 ms against 104.
   - Done: the cache keyed on the store's digest, the mesh's copy gone. A tile is 2.7 KiB where it was 9.1; the
     handheld's Repack tour loads a third fewer models again (8,901 against 13,830), the first by stop 80 where it
     was 36, ends 0.9 GiB smaller and reads 15.4 GiB from storage against 21.9.
   - Done: a tile nothing uses goes before any other cache's entry past the budget (`docs/architecture.md`). The
     same tour loads no model again and holds them all at its end, with as many asks of the tiles answered and its
     frames where they were; 13.5 GiB read from storage, 2.2 GiB swapped out against 2.7.
   - Left: nothing of this item. The process ends as large, 8.2 GiB, with 1.3 GiB of its heap free at the most:
     item 3's.
   - Held by: the caches' line a stop (models loaded again, tiles found, read and made), the handheld's Repack
     tour, the heap's fields a place.

3. **The handheld runs out of memory on the Repack, with a fifth of its heap free.** Available memory fell to
   862 MiB, 2.7 GiB went to swap and 1.6 GiB came back, tasks stood stalled on storage for 114.5 s and on memory for
   12.7 s of 3,304, and the read of the system's memory the caches' budget waits on took over 30 ms at 36 stops of
   155, 86 ms at the most. At stop 100 the heap held 1,929 MiB free of 8,674 taken, 22%, with 1,614 MiB of the
   process swapped out; the desk's heap holds 3.1% free at the most.
   - Found since: the free memory is what evicted tiles leave, 129 MiB free at the most with the navigator off,
     and 1,125 to 1,296 with the tiles a third their size and yielding first; and the machine is short without the
     navigator too, 1,306 MiB swapped out and 43 s stalled on storage. With item 2 done the tour swaps 2.2 GiB out
     and stalls 62 s on storage.
   - Found by heap profiles under a memory cap (`docs/research/2026-12-04-repack-heap-by-owner.md`): nothing holds
     the free memory apart. It is what the tiles took by the last land leg and gave back as the budget fell, and
     nothing asks for it over the rooms; with the heap in one arena the tour frees 0.3 GiB less, swaps more and
     stalls longer. What the process holds is outside the caches, 2.2 GiB at the first stop and 4.9 at the end.
   - Done: the tour's map asks a place to stand in the rooms a plan visits and in no other. It loaded every room a
     door enters, 7,251 cell stores and 1,038 MiB before the Repack's first stop, in every figure of memory a tour
     stated; the first stop stands 330 loaded.
   - Done: each cache's entry counts what it takes of the heap (`resource/entrybytes.hpp`). The caches stated 64% of
     what their loads held on the Repack and state 90%.
   - With both, one flight: the handheld's tour ends at 7.9 GiB against 8.2 and swaps 1.7 GiB out against 2.2, with
     every model still held, the same frames, and stalls no shorter (67 s on storage against 62). The game loads
     some 2,950 of the map's rooms itself along the land.
   - Left, the user's call: the cell placer's rows, which keep their vectors when a cell goes (`CellRows`), 131 MiB
     at the first stop and 640 at the land's end holding fewer than half the placements; `docs/architecture.md`
     refuses a held row's trim on a one-place figure of 59 to 104 MB.
   - Left, upstream's, each a proposal and a yes: a skinned drawable makes two copies of its source's vertices,
     normals and tangents to pose into, in its template and in every instance, which the ray tracer never writes
     (21 MiB of the Repack's templates at the first stop, the instances not measured); cell stores are never let go,
     679 MiB over the land; local scripts and their Lua containers made as an object enters the scene, 386 MiB.
   - Left, the fork's: OpenSceneGraph keeps a list an entry a graphics context in every drawable, buffer object and
     texture, 11 MiB of the Repack's templates at the first stop, with no context made under the ray tracer.
   - Held by: the heap's fields a place, `MachineStalls` a place, the caches' line a stop against a heap profile of
     the same leg (`heaptrack` in a capped cgroup).

4. **Every long frame is the game's change of cells.** It leads 98 to 100% of the frames over three medians on
   every tour but two Repacks, the desk's (2,334 of 3,014) and the AMD iGPU's (1,207 of 1,286), where the walk leads
   the rest. On the handheld's Repack they run 112 s past their legs' medians, 215 to 270 ms each at the worst, on
   the AMD iGPU's 131 s and 321 to 499 ms. The desk's 243.7 ms is three cells loaded in one frame, 23 ms of it the
   renderer's own hold. Under a profile a load is its objects inserted one by one on the frame thread: a collision
   object 34%, a scene instance 27%, a levelled creature 8%, an NPC 8%; an unloading is a fifth of the change,
   mostly the physics letting its objects go.
   - Look into: the cells of one crossing loaded a frame apart; a collision object made off the frame thread and
     only inserted on it; the physics removing a cell's objects as one batch.
   - Whose call: the user's yes for each, as upstream changes with their cost to a merge. Scene instances made by
     the cell preloader stay refused (`.notes/PERF.md`).
   - Held by: a tour's `hitch: led by update` findings, and `perf record` over a tour's two legs
     (`tour --legs=40,43`), since `./omw profile` records `bench` alone.

5. **The mirror's walk is half the desk's frame thread on the Repack.** 49.7% of its samples over two land legs,
   0.87 ms of a 3.9 ms frame at the median, and the row that leads 677 long frames. The graph's traversal is 59%
   of it and the cell streamer's collection 35%; a quarter of its leaves are table lookups and an eighth matrix
   arithmetic. On the handheld the same thread runs 0.6 instructions a cycle against the desk's 1.3 to 1.5, with
   558,000 cache misses a frame on the Repack, and its walk is 5.1 ms a frame on land; the AMD iGPU's is 11.6 ms,
   a third of its land frame.
   - Look into: which lookups a node pays every frame and whether a node that did not move pays them; where the
     misses fall, by `perf` on the handheld with the cache events.
   - Whose call: the fork's own code; its decisions in `docs/architecture.md` were not read again for this list.
   - Held by: the record's thread counters a place, `./omw release bench` on a Repack land view.

6. **A run on the AMD iGPU was a background task, and its record has no counters.** The harness there ran in the
   below-normal class at low I/O priority and memory priority 2, the scheduler's default for a task. On the Repack
   15,963 MiB of its 18,816 private were not resident with 13,759 MiB of the machine available, and 20,517 MiB were
   paged back in over 1.2 M hard reads. Its host rows are twice the handheld's, on a core at 52 to 59% of its
   nominal clock.
   - Done: the task made at
     [priority 4](https://learn.microsoft.com/en-us/windows/win32/taskschd/taskschedulerschema-priority-settingstype-element)
     (`tools/omw/remotewindows.py`); a leg's harness then runs in the normal class at I/O priority 2 and memory
     priority 5, as the desktop's shell beside it.
   - Left: the three tours flown again there, which every figure above waits on and which now carry the process's
     counts; the frame thread's cycles and clock in the record on Windows.
   - Whose call: the fork's own tool and code.

7. **A raise reads its whole file into a mapping of its own.** In three PBR legs a loose texture file was read
   2.5 times over and a chain of the content store 2.3 times, one file 17 times and one 36; each buffer of a
   megabyte or more is a fresh mapping, 7,385 MiB of them, which is the legs' page faults. What item 1 leaves of this
   is a first raise taken level by level.
   - Look into, after item 1: what is left, by the same `strace`; a hand keeping its buffer between reads, as
     `AGENTS.md` asks of a loader; texels held under the caches' budget while it has room.
   - Whose call: the fork's own for the hands; the reads go through the game's streams, where positioned reads and
     a larger buffer stay refused (`docs/architecture.md`), and the mapping threshold is decided there too.

8. **Smaller, each a look before a figure.**
   - The Repack outside the caches grows from 2,519 to 6,232 MiB on the desk. By a heap profile of the land
     (`docs/research/2026-12-04-repack-heap-by-owner.md`) the cell stores are 679 MiB of 2,526 grown, beside the
     ray tracer's host side at 786, models at 409 and scripts at 386: item 3's.
   - The navigator's worker takes half a processor on the Repack's land, on the desk and on the handheld: a tile
     that changes while cells load is made again by Recast, 3,426 of two legs' 42,824 asks at some 6 ms each, with
     no ask of the store; and a tile that comes to no mesh is made again at every ask, 75 of them. Upstream's.
   - `tlas` is the AMD iGPU's largest zone on land, 3.25 to 3.70 ms against the handheld's 1.57 to 2.00.
   - The navigator's tile store is a file a tile: a third of the read calls of three PBR legs, 0.8 KiB each, and
     161,584 reads of the handheld's drive on a vanilla tour.
   - A tour's first frame is the interface's: 81 ms on the desk's vanilla, 121 ms on its Repack, and the
     handheld's worst frame, 286 ms of 498.
   - The handheld's frame thread makes 1,566 write calls a second of forty bytes, 1.3 M a tour; the desk makes
     10,026 a tour. Not traced to a descriptor.
   - Device memory stands at its budget on the handheld's PBR tour, with 408 MiB of structures moved against the
     desk's 58.

## What a tour says now

A place's record gained `process` (the processor time in the process's code and in the system's, faults, read and
write calls and their bytes, the storage's own bytes, switches), `machine` (stalls on memory and on storage, bytes
swapped), `host` (anonymous memory and the heap), and residency's sums over the place: operations, bytes uploaded,
bytes uploaded again, bytes copied. The log's line of the caches a stop names the navigator's tiles, which were
70% of its total and in none of its terms, with what their store answered and what it was handed. The report prints
each under its place and over the run.

## What it does not say yet

- On Windows: the frame thread's counters, the storage's bytes, the switches, the machine's stalls.
- A raise's bytes split into a first raise and a level that had stood; a row that lost its tenant and took the same
  file again counts as new.
- The caches' line in the record: models loaded again and tiles found are the log's alone.
- Storage by device, the card's draw and the bus's traffic: a sampler beside the tour read them this round.
- The bytes a frame writes to the device's tables.
