# What the tours leave to pursue

Three contents on the desk and the handheld, each flown twice, at `961a498710`; the figures are in
`docs/research/2026-12-05-three-machines-and-a-texture-with-no-want.md`, and what the heap holds by owner in
`docs/research/2026-12-04-repack-heap-by-owner.md`. In the order recommended: what a player feels on every machine
first, then what every frame pays, then what one content or one machine pays. Nothing here is decided, and nothing in
`.notes/PERF.md`'s refusals or `docs/architecture.md`'s is asked again without a figure they were taken without.

**Each estimate is the measured cost of what the change would remove**: the most it can give back, and not a
promise of it. Where a share is taken off a profile, the estimate says so.

1. **A change of cells is loaded on the frame thread, in one frame.** `update` leads every long frame on the desk,
   152, 190 and 1,456 frames over three medians of its flights and 260.4 ms at the worst, three cells loaded in one
   frame; on the handheld it leads 600, 579 and 1,898, at 140 to 413 ms. Under a profile a load is its objects
   inserted one by one: a collision object 34%, a scene instance 27%, a levelled creature 8%, an NPC 8%; an
   unloading is a fifth of the change, mostly the physics letting its objects go.
   - Look into: the cells of one crossing loaded a frame apart; a collision object made off the frame thread and
     only inserted on it; the physics removing a cell's objects as one batch.
   - Estimate: the desk's worst frame from 260 ms toward 87 with one cell a frame, if the three cost alike, and
     toward 57 with the collision objects made off the thread, by the profile's 34%; the handheld's 140 to 413 ms by
     the same shares. A batch removal takes up to a fifth off a change.
   - Whose call: the user's yes for each, as upstream changes with their cost to a merge. Scene instances made by
     the cell preloader stay refused (`.notes/PERF.md`).
   - Held by: a tour's `hitch: led by update` findings, and `perf record` over a tour's two legs
     (`tour --legs=40,43`), since `./omw profile` records `bench` alone.

2. **A frame writes the instance table and rebuilds the structure over it though the scene stands.** `upload` is
   0.52 ms of the desk's 1.96 ms vanilla land frame at the median, staging 539 KiB of buffers a frame for 10,186
   instances, and `tlas` 0.28 ms, the desk's largest zone on land; the handheld's are 1.91 and 2.14 ms.
   - Look into: what of the instance table a frame writes when no placement moved, and what the structure over it
     then rebuilds.
   - Estimate: up to 0.80 ms of the desk's 1.96 ms land frame, 41%, and up to 4.05 ms of the handheld's 24.16, 17%,
     on every frame nothing moved.
   - Whose call: the fork's own code; `docs/architecture.md` was not read for a refusal of this.
   - Held by: `bufferBytes` a place over its frames, the `upload` and `tlas` rows, `./omw release bench` on a land
     view, `./omw repeat --pairs=10`.

3. **The sprites' composite under a weather that falls is the handheld's largest zone.** Under snow, an ash storm
   and blight on vanilla `puffs` is 4.9, 5.8 and 4.6 ms a leg's median, and 9.6 and 9.0 under the Repack's blizzard
   and blight at the most, with a p99 of 8.1 to 21.0, and on the desk's Repack tour 205 frames of it stand over ten
   medians, with 11 bins outgrown: sprites binned whole
   (`docs/research/2026-12-05-the-sprite-list-outgrown-at-a-cells-arrival.md`).
   - Look into: what a falling sprite costs by how much of the picture it covers, by the bin's entries a frame over
     a leg under snow.
   - Estimate: up to 4.6 to 9.6 ms a frame on the handheld under those weathers, and its p99 of up to 21.0 ms; how
     much of it a sprite binned by what it covers gives back is what the look says.
   - Whose call: the fork's own code.
   - Held by: the zone's worst a place, `./omw noise` and `./omw repeat` for a change to what it draws.

4. **The mirror's walk, and a frame thread at half an instruction a cycle.** The walk is 0.86 ms of the desk's
   3.96 ms Repack land frame and 5.01 of the handheld's 27.14. The two run the same 29 to 31 million instructions a
   frame there, the desk at 1.32 a cycle and the handheld at 0.54, and 15 million on vanilla at 1.42 and 0.55. Under
   a profile the graph's traversal is 59% of the walk and the cell streamer's collection 35%; a quarter of its
   leaves are table lookups and an eighth matrix arithmetic.
   - Look into: which lookups a node pays every frame and whether a node that did not move pays them; where the
     misses fall, by `perf` on the handheld with the cache events.
   - Estimate: up to three eighths of the walk by the profile's leaves, 1.9 ms of the handheld's Repack land frame
     and 0.32 ms of the desk's, if a node that did not move paid neither its lookups nor its matrices.
   - Whose call: the fork's own code; its decisions in `docs/architecture.md` were not read again for this list.
   - Held by: the record's thread counters a place, `./omw release bench` on a Repack land view.

5. **The cell placer's rows keep their vectors when a cell goes** (`Rtx::CellRows`): 131 MiB at the Repack's first
   stop and 640 at the land's end, holding fewer than half the placements. The handheld's Repack flight ends at
   6.2 GiB anonymous with 1.8 GiB swapped out at the most, reads 0.9 GiB of it back in and stalls 7.1 s on memory.
   - Estimate: at least 320 MiB back at the Repack's land's end, a sixth of what the handheld had swapped out; what
     of the 7.1 s of stalls goes with it is not known.
   - Whose call: the user's. `docs/architecture.md` refuses a held row's trim on one place's figure of 59 to
     104 MB; this is a tour's.
   - Held by: the heap's fields a place, and a heap profile of the same leg (`./omw heap`).

6. **The sea is synthesised on every frame of a cell with water, in sight or not.** `waves` is 1.52 to 1.55 ms on
   the handheld on every land leg and in 27 of vanilla's 74 rooms and 40 of the Repack's 99: 6% of a land frame and
   11% of those rooms'. The desk's is 0.06 ms.
   - Look into: how many of those frames land a ray on water, by the trace's own count of sea pixels; whether the
     tiles of a frame that reached none can stand as they are, and what the next frame that reaches one then owes.
   - Estimate: 1.5 ms a frame on the handheld, 11%, in the rooms whose water no ray reaches, and on the land frames
     that see no sea, which are not counted yet. Nothing on the desk.
   - Whose call: the fork's own code; `docs/architecture.md` was not read for a refusal of this.
   - Held by: the zone's share a place, `./omw repeat --pairs=10` at a place by the sea.

7. **A flight reads half as much again from storage as it uploads.** The desk's Repack flight reads 18.1 GiB of
   files in 47,140 reads for 11.5 GiB uploaded, and uploads nothing again on any content. A texture asked again
   coarser than it stood, and planned whole for half a second, was not it: with that gone the desk's reads stand
   where they were, and the handheld's PBR flight alone reads 375 MiB less.
   - Look into: what a read takes of a file beside the levels asked, by `strace` over three legs as before, and a
     hand keeping its buffer between reads, as `AGENTS.md` asks of a loader.
   - Estimate: up to 6.5 GiB of a Repack flight's reads, 36%.
   - Whose call: the fork's own code.
   - Held by: the feed's read counts and `storageRead` a place.

## Waiting on a figure

- **The desk's Repack land is not one figure at one commit**: 3.93, 3.96, 4.12, 4.05 and 4.14 ms at the median
  over five flights in a row, and 4.12 on the last note's, while its vanilla stood at 1.93 to 1.97. The tiles a
  flight read from the navigator's store rose with it, 320,932 to 422,993, and the worker spent half its time
  building again the tiles a cell's arrival changed, which are kept since
  (`docs/research/2026-12-05-a-crossing-waits-behind-tiles-built-again.md`): vanilla's land went from 1.93 to 1.98 ms
  to 1.87 to 1.91 with it, and its worst frame from 92 to 30. Held next against the Repack's flights under that rule.
- **The AMD iGPU's frame times of 2026-12-05 are a Remote Desktop session's**, at `961a498710` as on the flights
  before it, and the last before them are `a7dd0f5659`'s: 5 to 15% over on land and 20 to 43% in rooms with every
  host row up, a vanilla room's walk 4.34 ms against 0.62, while that room's zones on the card sum to 14.7 ms against
  13.9. Nothing says yet that the code is
  not part of it. A record's header names its session from here on (`"session"`). The six flights at `856d7ba07c`
  the same day are all remote ones and stand with the remote ones before them: a vanilla room's walk 4.31 and 4.42
  ms against 4.24 and its frame 16.59 and 16.88 against 16.47, a PBR room's frame 18.94 and 19.18 against 18.38,
  where the flights whose record names no remote session had 0.70 and 14.08, 0.81 and 16.39. No fault on any of the
  six. Waiting on the user: the three contents' rooms and two land legs flown from a console session. Behind it, from 2026-12-04: `tlas` its largest
  zone on land at 3.78 to 4.31 ms against the handheld's 1.63 to 2.41, and the walk 13.72 ms a frame on the Repack's
  land against the handheld's 4.91.
