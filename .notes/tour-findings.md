# What the tours of 2026-12-03 leave to look into

Three contents on three machines at `54f89a32f1`; the figures are in
`docs/research/2026-12-03-tours-of-three-machines.md`, and what the heap holds by owner in
`docs/research/2026-12-04-repack-heap-by-owner.md`. In the order proposed: what a player feels at any pace first,
then what a figure at a player's pace has yet to confirm, then the measuring itself. Each item says whose call it
is. Nothing here is decided, and nothing in `.notes/PERF.md`'s refusals or `docs/architecture.md`'s is asked again
without a figure they were taken without.

1. **Every long frame is the game's change of cells.** It leads 98 to 100% of the frames over three medians on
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

2. **A texture lowered with room to spare comes back as a read and an upload.** Of the PBR tour's 37.8 GiB of
   uploads 84% are for a level the texture had already stood at, 58 to 60% of the Repack's 28 GiB, while the desk's
   arena held 4.8 GiB under a cap of 13.1. A want that falls is taken after half a second whatever room there is
   (`Residency::sWantHold`), and the raise reads the file and uploads the chain again: in three PBR legs a loose
   texture file was read 2.5 times over and a chain of the content store 2.3 times, one file 36 times, each buffer
   of a megabyte or more a fresh mapping. The handheld pays it in storage: 19.4 GiB read from its drive over the
   PBR tour, 2.1 M file pages read back after reclaim, and its upload row at 2.61 ms on PBR's land against
   vanilla's 1.84.
   - First: a walk at a player's pace, which no figure here is. A tour flies, and a want falls and rises faster
     under it than under a player.
   - Then look into: a fallen want lowering only what the plan needs for room, the two watermarks of
     `Rtx::ResidencyPlan` deciding it as they decide a raise; what then happens when the cap falls on a full arena,
     as the handheld's did on the Repack (1,612 MiB under 3,138 held). After it, what is left of the reads by the
     same `strace`, and a hand keeping its buffer between reads, as `AGENTS.md` asks of a loader.
   - Read first: what Unreal's streamer does with a level nobody wants while its pool has room. Its
     `r.Streaming.DropMips` defaults to dropping none by a
     [third party's listing](https://indxzero.github.io/ue544cvarwiki/articles/r.streaming.dropmips) of the
     variable; the engine's source was not read.
   - Whose call: the user's. "A texture's level follows its want" and the half second are the user's decisions
     (`docs/architecture.md`); this reopens them on a figure they were taken without.
   - Held by: `bytesUploadedAgainInAll` a place, the process's read bytes, `./omw repeat`. A raise's bytes are not
     yet split into a first raise and a level that had stood: a row that lost its tenant and took the same file
     again counts as new.

3. **The cell placer's rows keep their vectors when a cell goes** (`Rtx::CellRows`): 131 MiB at the Repack's first
   stop and 640 at the land's end, holding fewer than half the placements, on a handheld whose tour ends at
   7.9 GiB with 1.7 GiB swapped out.
   - Whose call: the user's. `docs/architecture.md` refuses a held row's trim on one place's figure of 59 to
     104 MB; this is a tour's.
   - Held by: the heap's fields a place, and a heap profile of the same leg (`./omw heap`).

4. **The mirror's walk is half the desk's frame thread on the Repack.** 49.7% of its samples over two land legs,
   0.87 ms of a 3.9 ms frame at the median, and the row that leads 677 long frames. The graph's traversal is 59%
   of it and the cell streamer's collection 35%; a quarter of its leaves are table lookups and an eighth matrix
   arithmetic. On the handheld the same thread runs 0.6 instructions a cycle against the desk's 1.3 to 1.5, with
   558,000 cache misses a frame on the Repack, and its walk is 5.1 ms a frame on land; the AMD iGPU's is 11.6 ms,
   a third of its land frame.
   - Look into: which lookups a node pays every frame and whether a node that did not move pays them; where the
     misses fall, by `perf` on the handheld with the cache events.
   - Whose call: the fork's own code; its decisions in `docs/architecture.md` were not read again for this list.
   - Held by: the record's thread counters a place, `./omw release bench` on a Repack land view.

5. **The AMD iGPU's `tlas`, its walk on the Repack, and its Repack bench outdoors.** Its three tours were flown
   again at an interactive program's priority and stand where they stood as a background task
   (`docs/research/2026-12-04-three-machines-again.md`), so the figures are the machine's: `tlas` its largest zone
   on land at 3.46 to 4.16 ms against the handheld's 1.61 to 2.40, and the walk 11.05 ms a frame on the Repack's
   land against the handheld's 5.09. Its Repack bench stands 19 to 20% over `.notes/PERF.md`'s last figures
   outdoors, the ship 79.54 ms against 66.77, and where it stood in the guild; the time is the card's, and what
   moved it was not measured.
   - Look into: `tlas` by its build's inputs on that driver against the handheld's; the Repack's outdoor places
     again as a background task, the one thing known to differ between the two figures.
   - Whose call: the fork's own code and tool.
