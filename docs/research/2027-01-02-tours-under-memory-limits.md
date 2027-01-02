# Whole tours under memory limits, on two machines — 2027-01-02

Every place of a tour, flown with the vitals board watching: on the desk with and without a cap on its memory, and on
the handheld.

- **Vanilla keeps its pace down to 1.5 GiB.** Less memory costs reads on the frame's thread, seen in the p99 and never
  in the median.
- **The mod list's whole tour needs 6 GiB, and needed 7.** The heap kept what the caches let go; it gives it back now.
  What still grows is no cache: the game keeps every cell it ever loaded.
- **The longest frames are cell crossings computed on the frame's thread**, on both machines and under every cap. The
  card, the locks and the disk are small beside them.
- **Six things the board named were faults, and are mended** (below).

Release builds, 800x600, `tour --every=1`. The desk is a high-end NVIDIA laptop GPU. A cap is the process's own, page
cache included, with no swap, and each run there began with the content out of the page cache. A tour flies about 24
times faster than a player runs, so it overstates how often anything happens in a second, and not what one crossing
costs.

## The tours

Milliseconds; median and p99 are the median leg's. `held` is the anonymous memory at the end. At `c82b4522c0`, with
every mend but the heap's, but for the rows marked: ¹ at `424105eb8a`, before them, and ² with the heap's as well.

| machine, content, cap | land | rooms | worst frame | held | time measured |
|---|---|---|---|---|---|
| desk, vanilla, none, three flights | 1.90 to 1.92, 10.4 to 10.6 | 1.20 to 1.23, 1.56 to 1.60 | 25 to 27 | 1.8 GiB | 74 s |
| desk, vanilla, 4 GiB ¹ | 1.93, 10.5 | 1.23, 1.55 | 27 | 1.8 GiB | 74 s |
| desk, vanilla, 2 GiB | 1.92, 11.3 | 1.30, 1.64 | 38 | 1.3 GiB | 77 s |
| desk, vanilla, 1.5 GiB | 1.91, 14.0 | 1.24, 1.55 | 58 | 1.2 GiB | 77 s |
| desk, PBR replacers, none ¹ | 2.15, 11.0 | 1.33, 1.71 | 28 | 2.1 GiB | 83 s |
| desk, mod list, none | 3.64, 21.1 | 2.09, 2.88 | 234 | 8.2 GiB | 456 s |
| desk, mod list, 8 GiB ¹ | 3.70, 21.3 | 2.26, 3.03 | 215 | 7.3 GiB | 464 s |
| desk, mod list, 7 GiB | finished; its times are not comparable, as a build ran beside it | | | 6.9 GiB | |
| desk, mod list, 6 GiB | ended by the system at stop 43 of 153 | | | | |
| desk, mod list, 6 GiB ² | 3.58, 21.2 | 2.31, 3.14 | 249 | 5.1 GiB | 471 s |
| desk, mod list, 4 GiB ¹ | ended by the system at stop 31 of 153 | | | | |
| desk, mod list, 3 GiB ¹ | ended by the system at stop 27 of 153 | | | | |
| handheld, vanilla, none ¹ | 22.2, 54.7 | 13.1, 17.4 | 122 | 1.7 GiB | 775 s |
| handheld, vanilla, none | 22.2, 53.8 | 13.1, 14.7 | 126 | 1.7 GiB | 772 s |
| handheld, mod list, none ¹ | 25.3, 78.6 | 16.0, 22.3 | 408 | 6.6 GiB | 2564 s |

Every flight that finished met no fault.

## Where a slow frame's time goes

The p99 of a land leg, split by what the frame's thread was doing; the median leg's, at `424105eb8a`.

| run | ran | waited for something named | stood unnamed | ready, no CPU free |
|---|---|---|---|---|
| desk, vanilla | 10.3 | 1.2 | 0.19 | 0.02 |
| desk, mod list | 20.8 | 2.2 | 0.24 | 0.49 |
| handheld, vanilla | 37.7 | 22.8 | 7.25 | 0.20 |
| handheld, mod list | 66.1 | 25.7 | 7.28 | 0.29 |

- **It computes.** Of the desk's worst mod-list frame, 207 ms, the thread ran 204.5. That frame is one crossing into a
  dense city: loading and unloading the cells is 51% of it, and the walk of the changed world 29%.
- **The handheld's named wait is for the card**, which is the frame being paced.
- **The handheld's unnamed 7 ms were the controller's driver**, mended below.
- **The handheld's worst, 408 ms, had the disk in it too**: 98 ms of reads, as the flight came to the cells before
  their preload did and the crossing read the actors' parts itself. The loading screen stood over 247 ms of it.

## What less memory does

| vanilla on the desk | none | 4 GiB | 2 GiB | 1.5 GiB |
|---|---|---|---|---|
| models loaded, of them again | 4325, 0 | 4325, 0 | 18758, 14620 | 29537, 25496 |
| frames that reached the disk | 8 | 8 | 319 | 588 |
| read, GB | 1.42 | 1.43 | 1.92 | 2.34 |

- **The caches give way first, as meant.** They shrink to the budget the free memory leaves, models are let go and
  loaded again, and `cache-thrash` and `memory-low` say so.
- **Then the frame's thread reads.** Where memory is short, loading ahead is skipped by design, so a crossing loads what
  it needs itself. That is the p99's rise from 10.5 to 14.1 ms.
- **Then the heap gives back what it holds free.** What the caches let go stayed with the heap, which counted it as
  their room. But an arena's free memory serves that arena alone, and another grew: under 6 GiB the system ended the
  mod list with 1.5 GiB free on the heap, and under 7 the tour ended holding 2.2. Short of the caches' reserve of 1 GiB
  the heap is trimmed now, and the same tour finishes in 6 GiB with 0.4 left free.
- **What is no cache does not give way.** Outside the caches the mod list grows from 1.5 to 4.4 GiB over its 7,414
  cells, about 430 KB each, and vanilla by 0.5 GiB over 2,205. The game keeps a cell it loaded until it quits. This is
  what ends the mod list under less, and it is mended since (`2027-01-02-cells-let-go.md`). An earlier split by
  owner is in [the repack's heap](2026-12-04-repack-heap-by-owner.md).

**What a trim costs.** The same tour in 6 GiB, trimmed after 256 and after 512 MiB came free, beside 7 GiB with no trim.
A frame counts as held up where it stood 12 ms or more for no reason it can name, at a place where a flight with no cap
had none of 13.

| | frames held up | the longest |
|---|---|---|
| 7 GiB, no trim | 9 | 47 ms |
| 6 GiB, after 256 MiB | 7 | 42 ms |
| 6 GiB, after 512 MiB | 9 | 101 ms |

The run after 256 MiB trimmed 12 times, 20 to 55 ms each. Without a trim the heap's own report, read every 30 s, walks
all that is free, which is the likely cause of the same stalls and was not proven.

## What the board named, and what it was

How often a sign was raised over a whole tour, at `424105eb8a`, and on the handheld's vanilla tour after the mends.

| sign | desk, vanilla | desk, mod list | handheld, mod list | handheld, vanilla | the same, mended |
|---|---|---|---|---|---|
| `physics-behind` | 83 | 132 | 132 | 83 | 0 |
| `frame-unnamed` | 5 | 47 | 1401 | 460 | 37 |
| `frame-crowded` | 1 | 50 | 111 | 34 | 27 |
| `frame-disk` | 8 | 26 | 26 | 8 | 6 |
| `frame-waited`, for the Lua worker | 179 | 1233 | 1260 | 182 | 160 |

Mended, each in a commit of its own:

- **`physics-behind` was false.** After a teleport the physics holds a guess of its cost that allows one step, so the
  first frame of each stop raised it. It is raised from a measured cost alone now.
- **`frame-unnamed` on the handheld was SDL's own driver for its controller.** Every 200 polls it sends three reports
  and waits for each, 8 ms at a time, on the thread that polls. The kernel's driver does the job now. The unnamed
  p99 of a land leg went from 7.3 to 0.5 ms, and the rooms' whole p99 from 17.4 to 14.7. Three of the mod list's legs,
  flown again, had 23 such frames in place of 49; what is left there was not traced.
- **The enchanted glow's 32 pictures were read on a frame**, the first that showed one.
- **Magic was read as it showed.** A spell's default bolt, hit and area, the glow of a caster's hands, an effect's icon
  in the HUD, and all of what an actor casts from an item. One room showed each of these, and shows none now.
- **The heap kept what the caches let go**, as above.
- **Windows' thread times moved in ticks of 15.6 ms**, so a thread that lived shorter had run for nothing. They are
  counted in cycles now, as the frame's own are.

Looked into, and left:

- **The Lua worker's waits are work**: the scripts of the actors that arrived start. None is in a longest frame.
- **The desk's unnamed frames are the card driver's own lock**, 1 to 1.6 ms, and a few waits in the C library.
- **A texture's file opened up to 26 times is no fault.** The levels are let go as the flight leaves and read as it
  comes back, and no run uploaded a level again that still stood.
- **A few frames a tour still reach the disk** with memory to spare, eight in vanilla's 42,473. They are single files at
  a crossing the preload had not finished.

## What was not measured

- Windows. Both test suites pass there; the tour was put off.
- The handheld under a cap, or with the heap's mend, and the PBR replacers on it.
