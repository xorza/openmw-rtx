# The content arena's deadlocks at its cap — 2026-12-02

Why the handheld's PBR tour outran cells, what the arena held when it did, and what each fix made of it. Release builds
at `3f1547c4e8` and `d0b7646b66`, `tour --every=1 --expected=pbr --legs=1-12`: on the handheld, and on the desk with
`--memory-budget` held to the handheld's. A crossing is given up when ten seconds bring the world no nearer whole.

## What was seen

Of six flights on the handheld two outran nothing and four outran 6 to 9 cells. Three to eight crossings were given up
in five of them, each a worst frame of over 10 s. Every one waited for the room of 1 to 19 textures whose texels had
come. On the desk two budgets of seven stalled: **where the cap lands against the chunks decides it.**

## What the arena held at a crossing given up

- **It held a chunk past the plan, and one more passed the cap**: 74 chunks against 73, 5,028 MiB held under 5,073.7.
  The textures that waited needed a fourth chunk of their class.
- **The chunk past the plan was the small classes' slack**, ten slabs' worth of free slots, which no single step could
  empty; a chunk wanted weighed only a chunk emptied in one step.
- **The lowerings that would have made room waited for the same class as the arrival.**
- **A view's scene pinned eleven chunks** by 37 textures and 21 meshes, which no hand-over of the world's may move.
- **On the desk at 6,013 MiB the fault was the mirror**: small classes found no piece while 53 medium chunks could have
  been emptied into their classes' room elsewhere.

With a slab drained where no chunk empties in one step, and a chunk in transit let past the cap, no crossing was given
up on either machine: the desk's seven budgets flew with no fault, its frame's median 2.19 to 2.27 ms against 2.16 to
2.20.

## The outruns the fix left

Column 0 of leg 7 was still outrun in some flights, with no stall: 22 of its 41 frames had content waiting for room, and
geometry arrived on each of the 19 that lacked nothing. **The fault was the rule's**, which covered a column only by a
frame that lacked nothing and on which nothing arrived. A column is now held to a frame that lacks nothing.

## A view's scene handed over while it holds room up

A drain may take a slab whoever owns its slots, three flights a row on the handheld:

- **Handed over on drawn frames alone**: 7 to 9 crossings given up, since the wait for a whole world draws nothing and
  the drain waited through it.
- **On covered frames too**: none given up, but 597 to 809 frames a flight waited, as each hand-over stopped at the
  first slot that was the other's.
- **Each hand-over moving its own slots past the other's** is what stands: 36 to 38 frames waited, a mesh stands nothing
  on 12% fewer frames than before, and a stand-in draws on 5% more.

## A slab as long as its class needs

A slab was a piece or a whole chunk, so fifteen classes each held a chunk for 2 to 30 textures: 618 MiB free inside
4,032 of medium chunks. A slab is now the shortest power-of-two run of pieces that holds eight slots. On the handheld,
three flights each:

| a flight | before | slabs by class |
|---|---|---|
| textures below their want, summed over the legs | 34 to 71 | 0 |
| measured frames a mesh stood nothing | 1859 to 1984 | 564 to 577 |
| measured frames a stand-in drew | 2154 to 2170 | 1336 to 1395 |
| content held at the most, MiB | 5284 to 5348 | 5120 |
| bytes copied, MiB | 780 to 799 | 571 to 577 |
| the legs' p99 median, ms | 94.6 to 94.8 | 93.1 to 94.1 |

On the desk, whose content fits, the copies fell to 198 to 385 MiB from 484 to 575 and the frame stood. A mesh waited
more often there in five budgets of seven, since a class whose slab is full waits for a run.

## What the below-want count counted

The count took every demanded tier, the hidden one among them. Under a 4,600 MiB budget on the desk it read 55, 43 and
17 textures below their want over three legs, **every one of them hidden**; under 4,000 some nine in ten were. It is now
taken over what is shown. The handheld's 34 to 71 above are of the count as it was.
