# What the tours of 2026-12-05 leave to look into

Three contents on the desk and the handheld, each flown twice, at `f133828537` and `86a81ded5a`; the figures are
in `docs/research/2026-12-05-tours-of-the-desk-and-the-handheld.md`. The AMD iGPU's flights met no fault and ran in a
Remote Desktop session, so their frame times are held against nothing and what names that machine's stands on
`docs/research/2026-12-04-three-machines-again.md`; what the heap holds by owner stands on
`docs/research/2026-12-04-repack-heap-by-owner.md`. In the order proposed: what a player feels at any pace
first, then what a figure has yet to confirm, then the measuring itself. Each item says whose call it is. Nothing
here is decided, and nothing in `.notes/PERF.md`'s refusals or `docs/architecture.md`'s is asked again without a
figure they were taken without.

A place's counts now hold its arrival as well as its measured frames, so no upload, read or copy below is held
against a note before `f133828537`.

1. **The navigator's tiles: a flight outruns the generator, and a tile takes a block.** Every flight hands the
   store tiles, 7 to 29% of what it asks, and the store has no cap, but it is not filling with keys nothing reads:
   97.6% of what a flight hands over the next asks, three in four stand where no flight before had asked, and over
   eight flights of four legs the tiles handed over fall by an eighth a flight. A position has one key, and 5% of
   them two (`docs/research/2026-12-05-the-navigators-tiles-over-eight-flights.md`). The tiles under a boat a script
   turns, which were written at every load and then kept out, are the bake's again: the mesh holds an object where
   it last rested, and standing at Vivec builds nothing where it built 45.6 tiles a second
   (`docs/research/2026-12-05-what-moves-under-the-navigator.md`).
   - A tile takes a block: the desk's 374,027 are 643 MiB in 1,534 MiB of blocks. Look into: the tiles of a cell
     in one entry.
   - Whose call: the user's. The first flight's hold under the loading screen is the generator's, was dropped, and
     is not asked again.
   - Held by: `navigatorStoreWrites` a place, and the store's bytes against its blocks.

2. **Every long frame on the desk is the game's change of cells, and every other one on the handheld is the
   card's.** `update` leads all 106, 169 and 1,497 frames over three medians of the desk's flights, 273.9 ms at the
   worst, three cells loaded in one frame. On the handheld it leads 590, 576 and 1,911, at 144 to 371 ms, and
   `finish` leads 663, 719 and 2,212 more, the frame thread waiting on the frame before. Under a profile a load is
   its objects inserted one by one on the frame thread: a collision object 34%, a scene instance 27%, a levelled
   creature 8%, an NPC 8%; an unloading is a fifth of the change, mostly the physics letting its objects go.
   - Look into: the cells of one crossing loaded a frame apart; a collision object made off the frame thread and
     only inserted on it; the physics removing a cell's objects as one batch.
   - Whose call: the user's yes for each, as upstream changes with their cost to a merge. Scene instances made by
     the cell preloader stay refused (`.notes/PERF.md`).
   - Held by: a tour's `hitch: led by update` findings, and `perf record` over a tour's two legs
     (`tour --legs=40,43`), since `./omw profile` records `bench` alone.

3. **The sprites' composite under a weather that falls is the handheld's largest zone.** Under snow, an ash storm
   and the Repack's blight `puffs` is 4.9, 5.8 and 7.0 ms a leg's median with a p99 of 8.2 to 20.3, and on the
   desk's Repack tour 205 frames of it stand over ten medians, with 11 bins outgrown: sprites binned whole. Its
   one long frame on the second leg, the handheld's worst on vanilla and PBR, was the sprite list outgrown at a
   cell's arrival, which it now has room for
   (`docs/research/2026-12-05-the-sprite-list-outgrown-at-a-cells-arrival.md`).
   - Look into: what a falling sprite costs by how much of the picture it covers, by the bin's entries a frame over
     a leg under snow.
   - Whose call: the fork's own code.
   - Held by: the zone's worst a place, `./omw noise` and `./omw repeat` for a change to what it draws.

4. **The sea is synthesised on every frame of a cell with water, in sight or not.** `waves` is 1.52 to 1.56 ms on
   the handheld on every land leg and in 27 of vanilla's 74 rooms and 40 of the Repack's 99: 6% of a land frame and
   11% of those rooms'. The desk's is 0.06 ms.
   - Look into: how many of those frames land a ray on water, by the trace's own count of sea pixels; whether the
     tiles of a frame that reached none can stand as they are, and what the next frame that reaches one then owes.
   - Whose call: the fork's own code; `docs/architecture.md` was not read for a refusal of this.
   - Held by: the zone's share a place, `./omw repeat --pairs=10` at a place by the sea.

5. **What is left of the textures raised again.** The desk uploads nothing again on any content. A full arena
   still does: the handheld's PBR flight uploads 4.35 GiB again of 23.2 and copies 11.0 GiB on the card, its arena
   at 5,120 MiB under a cap of 5,062, and reads 16.0 GiB from storage where the desk reads 6.5.
   - A full arena. Look into: what the cache gives up first there, and whether a level a copy lowered is one a near
     want is about to raise.
   - The reads: the desk's Repack flight reads 18.5 GiB of files in 47,268 reads for 11.8 GiB uploaded. Look into:
     what a read takes of a file beside the levels asked, by `strace` over three legs as before, and a hand keeping
     its buffer between reads, as `AGENTS.md` asks of a loader.
   - What arrives late in view: a texture is drawn as its stand-in on 130, 249 and 2,143 frames of the desk's
     flights and 146, 726 and 3,279 of the handheld's, and a placement before its mesh stood on 7, 18 and 60 and on
     25, 141 and 120. Look into: whether a player's pace draws any, as a flight outruns one.
   - A row with no want yet reads as wanting level 0 (`TexturePlanRow::mWanted`, `TextureTable::getWant`), which
     the rule for a fall that lowers nothing answers and does not remove. A state of its own would reach the
     scene's texture table.
   - Whose call: the user's for the state of its own and for what a full arena gives up; the reads are the fork's
     own code.
   - Held by: `bytesUploadedAgain` and `bytesCopied` a place, the feed's read counts, a tour's `stand-in` and
     `late-stand` findings, `./omw repeat`.

6. **The cell placer's rows keep their vectors when a cell goes** (`Rtx::CellRows`): 131 MiB at the Repack's first
   stop and 640 at the land's end, holding fewer than half the placements. The handheld's Repack flight ends at
   6.5 GiB anonymous with 1.9 GiB swapped out, reads 0.6 GiB of it back in and stalls 7.7 s on memory.
   - Whose call: the user's. `docs/architecture.md` refuses a held row's trim on one place's figure of 59 to
     104 MB; this is a tour's.
   - Held by: the heap's fields a place, and a heap profile of the same leg (`./omw heap`).

7. **The mirror's walk, and a frame thread at half an instruction a cycle.** The walk is 0.90 ms of the desk's
   4.12 ms Repack land frame and 4.91 of the handheld's 27.32. The two run the same 29 to 31 million instructions a
   frame there, the desk at 1.24 a cycle and the handheld at 0.50, and 15 million on vanilla at 1.47 and 0.49. Under
   a profile the graph's traversal is 59% of the walk and the cell streamer's collection 35%; a quarter of its
   leaves are table lookups and an eighth matrix arithmetic.
   - Look into: which lookups a node pays every frame and whether a node that did not move pays them; where the
     misses fall, by `perf` on the handheld with the cache events.
   - Whose call: the fork's own code; its decisions in `docs/architecture.md` were not read again for this list.
   - Held by: the record's thread counters a place, `./omw release bench` on a Repack land view.

8. **What a frame writes of a scene that stands.** `upload` is 0.51 ms of the desk's 1.95 ms vanilla land frame at
   the median, a quarter of it, staging 540 KiB of buffers a frame for 10,190 instances, and 0.15 ms and 88 KiB in a
   room of 1,018; `tlas` is the desk's largest zone on land at 0.28 ms. The handheld's are 1.80 and 2.17 ms.
   - Look into: what of the instance table a frame writes when no placement moved, and what the structure over it
     then rebuilds.
   - Whose call: the fork's own code; `docs/architecture.md` was not read for a refusal of this.
   - Held by: `bufferBytes` a place over its frames, the `upload` row, `./omw release bench` on a land view.

9. **The desk's Repack flies 9% over the last note on land.** 4.12 ms at the median against 3.78, and 4.24 on the
   flight before, with a p99 of 30.5 against 28.7; its vanilla and PBR stand at 1.95 and 2.26 against 1.93 and 2.25,
   and the handheld's three within 1%.
   - Look into: the Repack's land legs flown at `a7dd0f5659` and at the head, back to back, and the rows that moved
     by `./omw record --against`.
   - Whose call: the fork's own tool.

10. **The AMD iGPU's frame times of 2026-12-05 are a Remote Desktop session's, and the last before them are
    `a7dd0f5659`'s.** Its six flights met no fault, and its gate and release tests are clean, but they flew 5 to 15%
    over the last note on land and 20 to 43% in rooms with every host row up, a vanilla room's walk 4.34 ms against
    0.62, while that room's zones on the card sum to 14.7 ms against 13.9. The machine had been started again and the
    tours ran in a remote session, and what session the last note's ran in is not recorded; the desk and the
    handheld stand within 1% over the same commits. Nothing says yet that the code is not part of it.
    - Look into: the three contents' rooms and two land legs flown from a console session at the head, and at
      `a7dd0f5659` if they do not fly the last note's figures.
    - Still open from 2026-12-04: `tlas` its largest zone on land at 3.78 to 4.31 ms against the handheld's 1.63 to
      2.41, and the walk 13.72 ms a frame on the Repack's land against the handheld's 4.91; `tlas` by its build's
      inputs on that driver against the handheld's.
    - Whose call: the user's for the session, the fork's own code and tool for the rest.
    - Held by: a place's host rows and `finish` against the same place at `a7dd0f5659`; a record's header names
      its session from here on (`"session"`).
