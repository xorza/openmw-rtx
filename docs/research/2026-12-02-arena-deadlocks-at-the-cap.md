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

## A view's scene handed over while it holds room up

The handheld's legs 1 to 12, three flights a row, with a drain free to take a slab whoever owns its slots and a
picture's scene handed over while it holds room up. Before: the three flights of the section above's rule at
`6ad93b9b45`.

| a flight | before | handed over on drawn frames | and on covered frames | and each scene's own slots moved past another's |
|---|---|---|---|---|
| crossings given up | 0 | 7 to 9 | 0 | 0 |
| worst frame, ms | 217 to 275 | 10115 to 10198 | 240 to 268 | 211 to 242 |
| the legs' p99 median, ms | 94.8 to 95.7 | 95.1 to 95.6 | 94.4 to 95.6 | 94.6 to 94.8 |
| content held at the most, MiB | 5376 | — | 5312 | 5284 to 5348 |
| measured frames a mesh stood nothing | 2156 to 2191 | — | 2247 to 2316 | 1859 to 1984 |
| measured frames a stand-in drew | 2021 to 2094 | — | 2151 to 2187 | 2154 to 2170 |
| frames a drain waited on another scene | 0 | 614 to 757 | 597 to 809 | 36 to 38 |
| drains given up | 48 to 64 | 54 to 58 | 56 to 64 | 64 to 90 |

- **A covered frame that hands no picture over stands the crossing its ten seconds**: the wait for the world to stand
  whole walks and hands the world over with no draw, the drain that had taken a slab of the doll's waited through it,
  and no other drain started beside it.
- **A slab of two scenes' slots took a frame an alternation** while each hand-over stopped at the first slot that was
  the other's: 600 to 800 waited frames a flight, and content standing late more often than before. With each
  hand-over moving its own slots past the other's, 36 to 38.
- **As it stands**: a mesh stands nothing on some 12% fewer frames, a stand-in draws on some 5% more, and the most
  held is 28 to 92 MiB lower. The desk's seven budgets fly with no fault.

## A slab as long as its class needs

A snapshot of the handheld's arena before: 21 classes of slots between 512 KiB and 8 MiB held 63 chunks, 4032 MiB,
for 3414 MiB of textures, 618 MiB free inside them and most of it in ten classes of 4 to 39 textures. Priced on that
snapshot, a slab the shortest power-of-two run of 4 MiB pieces that holds eight slots leaves 258 MiB free inside, and
two lengths, 16 MiB or a chunk, 330 MiB.

The handheld's legs 1 to 12, three flights a row, before (the flights of the section above as it stands) and with
slabs by class, a drain of any run and a chunk drained where the arena stands past its cap:

| a flight | before | slabs by class |
|---|---|---|
| faults, crossings given up | 0, 0 | 0, 0 |
| textures below their want, summed over the legs | 34 to 71 | 0 |
| measured frames a mesh stood nothing | 1859 to 1984 | 564 to 577 |
| measured frames a stand-in drew | 2154 to 2170 | 1336 to 1395 |
| content held at the most, MiB | 5284 to 5348 | 5120 |
| bytes copied, MiB | 780 to 799 | 571 to 577 |
| drains given up | 64 to 90 | 39 to 51 |
| frames a drain waited on another scene | 36 to 38 | 3 to 12 |
| the legs' p99 median, ms | 94.6 to 94.8 | 93.1 to 94.1 |
| the frame's median, ms | 28.79 to 28.81 | 28.63 to 28.73 |
| worst frame, ms | 211 to 242 | 226 to 320 |

The desk's seven budgets, one flight each, before and after: no fault and no crossing given up in either; bytes copied
484 to 575 MiB against 198 to 385; drains given up 15 to 23 against 7 to 18; measured frames a mesh stood nothing 73
to 158 against 58 to 188, more in five budgets of the seven; a stand-in drawn 791 to 848 against 772 to 880; the
frame's median 2.13 to 2.22 ms against 2.14 to 2.19. Nothing stands below its want on the desk at any of them, before
or after.

- **On the handheld the room given back is content**: nothing is below its want where 34 to 71 textures were, and a
  mesh stands nothing on under a third of the frames it did. Three flights more, before a drain given up gave its
  run up whole, came to the same: 481 to 562 frames a mesh stood nothing, 1301 to 1309 a stand-in drew, and a worst
  frame of 173 to 217 ms.
- **On the desk, whose content fits, a mesh waits more often**: a class whose slab is full waits for a run where the
  slack of its chunk-long slab was a slot at hand.

## What the below-want count counted

The count of textures below their want was taken over every demanded tier, the hidden one among them: a predicted
band's ground, which wants its finest level, and the plan lowers the least protected first. The desk's legs 9 to 11
under two budgets tighter than any above, one flight each, the count at a leg's most as it was and taken over what
is shown:

| `--memory-budget`, MiB | cap, MiB | every demanded tier | what is shown |
|---|---|---|---|
| 4600 | 3597 to 3661 | 55, 43, 17 | 0, 0, 0 |
| 4000 | 2995 to 2997 | 566, 441, 452 | 69, 61, 41 |

- **Under the first cap every texture counted was hidden**, and one leg's finding of a texture below its want for
  145 measured frames on end was of a texture no frame drew. Under the second, some nine in ten were.
- **The handheld's 34 to 71 above are of the count as it was**, and how many of them a frame drew is not known: no
  flight there has flown since.
- At 5400, a cap of 4397 MiB, the desk's twelve legs lower nothing by either count.

## What a test holds

`RtxResidencyTest.aCapThatFallsOnAFullArenaLowersThroughAChunkInTransit`: two chunks, both full, under a cap of one.
Held to the cap, nothing was lowered in a hundred hand-overs; given its chunk, the lowerings stand twenty-two textures
in two pieces of it beside thirty-three left their slabs, three chunks held at the most. With free chunks alone given
back, two chunks then stood under the cap of one for good; with one drained, one at the end.
