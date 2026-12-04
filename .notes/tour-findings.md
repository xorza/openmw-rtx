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

2. **What is left of the textures raised again.** A want that fell now lowers nothing while there is room, and a
   fall that lowers nothing is taken at once (`docs/architecture.md`, "A want that fell lowers nothing while there
   is room"; `docs/research/2026-12-04-textures-raised-again.md`): the desk's PBR tour uploads 3.6 GiB where it
   uploaded 37.8, none of it again, the same at a player's pace as at a flight's.
   - A full arena: the handheld's PBR tour still uploads 3.7 GiB again of 11.7, and copies 8.4 GiB on the card where
     it copied 1.5, a kept level given up for room and asked back. Look into: what the cache gives up first there,
     and whether a level a copy lowered is one a near want is about to raise.
   - The reads: the desk's Repack tour reads 18.5 GiB of files in 48,571 reads for 6.4 GiB uploaded, and its PBR
     tour 5.1 GiB in 5,659 for 3.6. Look into: what a read takes of a file beside the levels asked, by `strace`
     over three legs as before, and a hand keeping its buffer between reads, as `AGENTS.md` asks of a loader.
   - A row with no want yet reads as wanting level 0 (`TexturePlanRow::mWanted`, `TextureTable::getWant`), which
     the rule for a fall that lowers nothing answers and does not remove: 27 MiB of a PBR tour's uploads were
     still finer than anything asked. A state of its own would reach the scene's texture table.
   - One cell change on the PBR tour's eleventh leg is 42 to 61 ms under the change against 33 at a flight's pace,
     and the same at a player's; the leg flies 4% sooner, and whether the preloader had less time was not measured.
     It belongs with item 1.
   - Whose call: the user's for the state of its own and for what a full arena gives up; the reads are the fork's
     own code.
   - Held by: `bytesUploadedAgainInAll` and `bytesCopiedInAll` a place, the feed's read counts, `./omw repeat`.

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
