# The content arena's deadlocks at its cap — 2026-12-02

Why the handheld's PBR tour outran cells (`.notes/ISSUES.md`), what the arena held when it did, and what the same
legs do on the desk under a budget held to the handheld's. Release builds at master `3f1547c4e8` and `d0b7646b66`,
`tour --every=1 --expected=pbr --legs=1-12` on the PBR replacers' profile: on the handheld through `omw remote`, on
the desk's high-end NVIDIA laptop GPU with `--memory-budget`. A temporary dump of the ledger, the plan and what the
plan would move was written into the warning a crossing logs when ten seconds bring the world no nearer whole.

## The handheld's flights

| flight | cells outrun | crossings given up | worst frame, ms |
|---|---|---|---|
| 1 | 0 | 0 | 253 |
| 2 | 9: six of leg 11, three of leg 6 | 3 | 10152 |
| 3 | 6: leg 11 | 8 | 10160 |
| 4 | 9: six of leg 11, three of leg 6 | 3 | 10150 |
| 5, with the dump | 9: the same | 3 | 10166 |
| 6, with the dump | 0 | 3 | 10122 |

Every crossing given up logged textures whose texels had come and waited for room, 1 to 19 of them, with no cell and
no mesh lacking. The cells outrun are the columns flown while the crossings before them stood their ten seconds.

## What the arena held at a crossing given up

Three crossings on end of flight 5 and the first of flight 6, alike:

| | |
|---|---|
| cap, plan, held | 5073.7 MiB, 4964.0 MiB, 5028.0 MiB |
| chunks held, chunks the plan stands in | 74, 73 |
| what waited | 2 to 12 textures of one medium class, 1.75 MiB a slot, its three chunks full; the plan gave it 113 to 143 slots, a fourth chunk |
| what the plan would move | four lowerings from the 7 MiB class into that class, and one arrival into it |
| the medium classes | 63 chunks held, 63 planned: each class held what its live slots need |
| the small classes | 166 slabs in 11 chunks cut into pieces, 7 pieces free; packed, 156 slabs, 10 chunks |
| chunks that could empty in one step | none: 59 medium chunks of a class with no room elsewhere, 11 chunks holding a slot of another scene, 4 cut chunks wanting more free pieces than stood elsewhere |

- **No chunk could be asked**: the arena held a chunk past the plan, and one more passed the cap (5028 + 64 > 5073.7).
- **The chunk past the plan was the small classes' slack**, ten slabs' worth of free slots across them: a chunk wanted
  weighed only a chunk emptied in one step, and never packed the small slabs.
- **The lowerings that would have made room waited for the same class as the arrival.**
- **A view's scene pinned eleven chunks**: 37 textures and 21 meshes, a slot in 7 of the 11 cut chunks and in 4 medium
  ones, which no hand-over of the world's may move.
- **The medium chunks stand a fifth empty**: fifteen classes each held one chunk for 2 to 30 textures, some 800 MiB
  free inside 4032 MiB of medium chunks. The plan counts a chunk a medium slab, so this is room the cap is spent on,
  and not the fault.

## The same legs on the desk, by budget

| `--memory-budget`, MiB | cap, MiB | before: faults, crossings given up | after |
|---|---|---|---|
| 5948 | 4944 | 0, 0 | 0, 0 |
| 5980 | — | 0, 0 | 0, 0 |
| 6013 | 5010 | 54, 18 | 0, 0 |
| 6045 | — | 0, 0 | 0, 0 |
| 6077 | 5074 | 0, 0 | 0, 0 |
| 6110 | — | 12, 5 | 0, 0 |
| 6144 | 5140 | 0, 0 | 0, 0 |

- **Where the cap lands against the chunks decides it**: two of seven budgets stalled, the handheld's own cap not
  among them.
- **At 6013 the fault is the mirror of the handheld's**: meshes and textures of small classes found no piece, 39 to
  179 meshes with no room, while the arena held 73 chunks against a plan of 65 to 70 and 53 medium chunks could have
  been emptied into their classes' room elsewhere. A piece wanted weighed only a small slab.
- **After**, one flight a budget: the legs' p99 median 15.3 to 16.6 ms against 15.8 to 16.3 before, the frame's median
  2.19 to 2.27 ms against 2.16 to 2.20, the copies a flight 493 to 579 MiB against 479 to 545.

## Two candidates flown on the handheld

Each alone, behind a switch, one flight each, before the fix took its final form:

| | cells outrun | crossings given up | worst frame, ms |
|---|---|---|---|
| a slab drained where no chunk empties in one step | 6: three of leg 6, three of leg 7's column 0 | 0 | 521 |
| a chunk in transit past the cap by bytes | 3: leg 7's column 0 | 0 | 240 |

Neither stood a crossing its ten seconds. Both still outran cells, column 0 of leg 7 among them, which no flight
before had: no frame of those columns drew the world whole, with no crossing given up. The handheld left the network
during the flight of both together, and the fix as it stands has not flown there.

## The fix on the handheld, and the outruns it leaves

Legs 1 to 12 at `f76bad4d15`, three flights: no crossing stood its ten seconds in any; the first outran nothing and
the other two the three cells of column 0 at leg 7. Legs 1 to 7 flown twice more with the watch tallying what each
column's frames lacked: one flight outran nothing, the other the same three cells.

| column 0 of leg 7, 41 frames | frames |
|---|---|
| a cell of the band still to stand | 0 |
| demanded content standing nothing | 22: at the most 12 textures asked, 11 come and waiting for room, 6 meshes with no room |
| geometry arrived on the hand-over | 28 |
| lacking nothing | 19, on every one of which geometry arrived |

- **No stall**: the column's stream never idled. The thirteen frames on which nothing arrived all had content waiting
  for room, and the nineteen that lacked nothing all had geometry arriving: while content waits for room nothing
  arrives, and when room comes it does.
- **The fault was the rule's**: a column was covered only by a frame that lacked nothing and on which nothing arrived
  (`WorldLack::isWhole`), which a saturated column never shows. By the rule a column is now held to, a frame that
  lacks nothing, this one was covered nineteen times.

## What a test holds

`RtxResidencyTest.aCapThatFallsOnAFullArenaLowersThroughAChunkInTransit`: two chunks of medium slabs, both full, under
a cap of one. Held to the cap, nothing was lowered in a hundred hand-overs; given its chunk, the lowering stands
fifty-seven textures in one chunk of small slabs, three chunks held at the most, one at the end.
