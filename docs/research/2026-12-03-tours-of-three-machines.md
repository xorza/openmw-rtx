# Tours of three machines, and what a tour spends — 2026-12-03

Every content's whole tour (`./omw release tour --every=1`) on the desk, the handheld and the AMD iGPU at
`54f89a32f1`, read for what a flight spends beside its frames: memory, reads, uploads, faults, stalls. A tour draws
800x600 from 470x352 traced, so the desk's frame is its host's and the two small machines' their card's. The desk
and the handheld flew the working tree's harness, which counts what this note reads (`Platform::Process::Usage`,
`MachineStalls`, a place's host memory, residency's sums a place and its bytes uploaded again, the navigator's tiles
in the caches' line); the AMD iGPU builds the commit, so its tours carry none of them and a sampler of the system's
own counters ran beside each. The desk's tours were flown twice more with the counts, within a few per cent of the
commit's.

## Frames

The median over a kind's legs of a leg's median and of its p99, and the tour's worst frame, ms:

| machine | content | places | land | rooms | worst |
|---|---|---|---|---|---|
| desk | vanilla | 93 | 1.87, 13.60 | 1.18, 1.61 | 181.4 |
| desk | PBR | 93 | 2.22, 15.38 | 1.37, 1.94 | 92.2 |
| desk | Repack | 155 | 3.90, 28.98 | 2.06, 2.76 | 243.7 |
| handheld | vanilla | 93 | 24.11, 78.46 | 13.87, 17.74 | 152.7 |
| handheld | PBR | 93 | 28.22, 90.48 | 16.56, 21.08 | 228.5 |
| handheld | Repack | 155 | 27.31, 104.29 | 16.31, 21.19 | 498.2 |
| AMD iGPU | vanilla | 93 | 24.94, 78.60 | 13.39, 23.76 | 204.8 |
| AMD iGPU | PBR | 93 | 28.21, 87.29 | 15.81, 26.31 | 155.2 |
| AMD iGPU | Repack | 155 | 32.95, 115.43 | 15.05, 31.78 | 652.8 |

No tour met a fault; the Repack's four refusals are the expected ones on every machine.

**Every long frame is the game's change of cells.** Frames over three times their leg's median and 8 ms past it,
and the time they ran past that median, by the host row that led each (the desk's from its flights with the
counts):

| machine | content | frames | led by `update` | past the median, s | of measured, s |
|---|---|---|---|---|---|
| desk | vanilla | 462 | 462 | 6.5 | 79 |
| desk | PBR | 464 | 461 | 6.3 | 89 |
| desk | Repack | 3014 | 2334, and 677 by `walk` | 63.3 and 11.3 | 520 |
| handheld | vanilla | 311 | 309 | 18.8 | 837 |
| handheld | PBR | 306 | 302 | 21.4 | 967 |
| handheld | Repack | 1332 | 1314 | 112.4 | 2758 |
| AMD iGPU | vanilla | 296 | 292 | 18.1 | 875 |
| AMD iGPU | PBR | 283 | 278 | 19.4 | 986 |
| AMD iGPU | Repack | 1286 | 1207, and 59 by `walk` | 131.4 and 5.5 | 3360 |

The desk's worst on the Repack reads "243.7 ms, the game loading 3 cells, its crossing held 23.0 ms: update 221.8";
the handheld's 498.2 ms is the interface's 286 ms on a tour's third leg and its next seven are `update`, 215 to
270 ms; the AMD iGPU's eight worst are `update`, 321 to 499 ms of frames of 451 to 653. A tour's first frame is
the interface's on the desk too, 81 ms on vanilla and 121 ms on the Repack.

**The game's change of cells under a profile**: the Repack's land legs 40 and 43 on the desk under
`perf record -e task-clock -F 2999 --call-graph fp`, 47.7 s of the frame thread's time, loading among it. The
release build folds identical functions, so an area's sum is sound and a leaf's name may stand for its twin.

| the frame thread's time | share | s |
|---|---|---|
| the mirror's walk (`WorldMirror::mirror`) | 49.7% | 23.7 |
| residency's hand-over | 7.8% | 3.7 |
| the game's change of cells (`Scene::changeCellGrid`) | 6.7% | 3.2 |
| the renderer's hold at a crossing (`standWhole`) | 5.1% | 2.4 |
| the physics step | 4.1% | 1.9 |
| scripts, the interface, mechanics, Lua | 3.9%, 3.7%, 1.9%, 1.5% | 1.9, 1.7, 0.9, 0.7 |

- **A cell's load is its objects inserted one after another on the frame thread**, 2.09 s of the change's 3.22: an
  object's collision object 34.1% of it (`insertObjectPhysics` under the static's name, 26.0% in the object's own
  constructor), an object's scene instance 26.8% (`insertObjectRendering` under the activator's), a levelled
  list's creature placed 8.4%, an NPC's instance 8.0%, Lua's hook 4.0%. A cell's unloading is 21.9% of the change,
  its objects taken out of the physics 12.0%.
- **The walk** is the graph's traversal for 59% and the cell streamer's collection (`CellStreamer::collect`) for
  35%; a quarter of its leaves are table lookups (`get` 13.1%, `find` 11.8%) and an eighth matrix products,
  inverses and rotations.
- **Page faults** are 1.1% of the frame thread's time there and 1.6% of the other threads'.

## Textures raised again

`ResidencyReport::mBytesUploadedAgain` counts an upload for a level its texture's tenant had been uploaded for
before, or a coarser one: a texture lowered and raised again. A whole tour's uploads, MiB:

| machine | content | uploaded | of it again | the arena held at most | its cap at the least |
|---|---|---|---|---|---|
| desk | vanilla | 347 | 276, 80% | 448 | 13544 |
| desk | PBR | 38753 | 32470, 84% | 4928 | 13421 |
| desk | Repack | 28814 | 16760, 58% | 1744 | 13021 |
| handheld | PBR | 39773 | not counted | 5120 | 4998 |
| handheld | Repack | 29287 | 17446, 60% | 3138 | 1612 |

On land the share is 86% on PBR and 63 to 64% on the Repack, in rooms 82% and 45 to 46%; a tour's first place,
which stands everything for the first time, 13 to 27%. The desk never came within 8 GiB of its cap, so nothing
there was lowered for room: each lowering was a want that fell (`Residency::sWantHold`), and each raise read its
file and uploaded its chain again.

**The reads behind them.** Texel reads over a tour, and the process's own count of what its read calls moved:

| machine | content | texel reads | their bytes, MiB | read calls, MiB | of them from storage, MiB | page faults |
|---|---|---|---|---|---|---|
| desk | vanilla | 21933 | 447 | 1666 | 0 | 0.95 M |
| desk | PBR | 21235 | 20063 | 50092 | 1 | 7.37 M |
| desk | Repack | 101323 | 38667 | 46008 | 16 | 14.51 M |
| handheld | vanilla | 21788 | 444 | 1681 | 891 | 4.44 M |
| handheld | PBR | 21048 | 19713 | 49462 | 19820 | 7.63 M |
| handheld | Repack | 98354 | 37522 | 44198 | 21883 | 14.45 M |

Three PBR land legs on the desk under `strace` (legs 2 to 4 and the loading before them, 12,233 MiB in 166,533
read calls):

| what was read | MiB | calls | distinct files, MiB on disk | times over |
|---|---|---|---|---|
| the content store's chains | 6899 | 26376 | 9274, 3049 | 2.27, one file 36 times |
| loose texture files | 4842 | 11739 | 1445, 1916 | 2.52, one file 17 times |
| content files | 336 | 43932 | | |
| archives | 77 | 10856 | 3, 471 | 0.16 |
| the navigator's tile store | 41 | 54750 | 27376, 41 | 1.00 |

- **A texture file is read whole each time**, never a part of it: 910 of the 1,445 twice or more and 201 four times
  or more, in three legs.
- **Every buffer of a megabyte or more is a mapping of its own** (the allocator's threshold,
  `docs/architecture.md`): 2,320 anonymous maps of 7,385 MiB in those legs, 1,852 of them under 4 MiB, 425 of 4 to
  16 MiB and 43 larger, against 1.92 M faults, 7,482 MiB of pages, the process had taken by the third leg's end.
- **The navigator's tiles are a file each**, 0.8 KiB a call: a third of the read calls for 41 MiB.

## Host memory

Anonymous memory after the first stop and at the end, MiB, and the caches under `Resource::CacheBudget`:

| machine | content | anonymous | caches held, of a budget | of them the navigator's tiles | tiles found, of asks | models loaded again |
|---|---|---|---|---|---|---|
| desk | vanilla | 812 → 2481 | 1105 of 57879 | 783 | 13899 of 170039 | 0 |
| desk | PBR | 953 → 2733 | 1150 of 57362 | 797 | 14204 of 173598 | 0 |
| desk | Repack | 2957 → 13324 | 7100 of 52883 | 5023 | 37437 of 567409 | 0 |
| handheld | vanilla | 728 → 2434 | 1126 of 8793 | not logged | | 0 |
| handheld | PBR | 879 → 2658 | 1161 of 4807 | 805 | 16007 of 192284 | 0 |
| handheld | Repack | 2629 → 9100 | 3039 of 3775 | 1422, 2412 at the most | 49383 of 641289 | 4996 |

- **The navigator's tiles are 69 to 71% of what the caches hold** on the desk's tours, and 71% at their most on
  the handheld's Repack; 6.6 to 8.3% of the asks find one. The desk's Repack keeps 480,303 tiles with 714 in use.
- **On the handheld's Repack the budget fell from 7,614 MiB to 2,284 as the process grew**, and the first model
  was loaded again at stop 36, with 3,342 MiB held of 3,743 and 2,225 of them tiles. By the end 4,996 models, 4,378
  scene templates, 4,339 collision shapes and 117 animations had been loaded a second time. In a room, at stop 97,
  18 tiles were in use and 191,602 kept, 1,442 MiB of 2,697.
- **Outside the caches the desk's Repack grows from 2,519 to 6,232 MiB**: 7,251 cell stores are loaded after the first
  stop and 11,207 by the end, none let go, and a room adds about 4 MiB with no cell new to the game.
- **The handheld's Repack ends with 1,312 MiB of its heap free** of 9,103 taken, 1,929 at the most, where the
  desk's ends with 88 of 13,464.

## The handheld under the Repack

| over the tour | vanilla | PBR | Repack |
|---|---|---|---|
| available memory at the least, MiB | 8656 | 4767 | 862 |
| swapped out, in, MiB | 0, 1 | 262, 107 | 2739, 1611 |
| tasks stalled on memory, s | 0.0 | 1.7 | 12.7 |
| tasks stalled on storage, some and every one, s | 3.8, 3.6 | 7.0, 6.5 | 114.5, 105.7 |
| the process's faults that waited on storage | 2 | 21088 | 133294 |
| file pages read back after reclaim | 245 | 2.10 M | 2.31 M |
| read from the internal drive, MiB, reads | 709, 161584 | 19808, 206164 | 3757, 598570 |
| read from the removable card, MiB, reads | 182, 5694 | 0 | 17636, 226546 |
| the card busy, s | 17.4 | 0 | 400.7 |
| the system's memory read slowest, ms; stops over 10 and 30 ms | 7.8 | 7.1 | 86.0; 62 and 36 of 155 |

- **The PBR tour reads 19.4 GiB from the drive**: the files a raise reads again no longer stand in the page cache,
  2.1 M of whose pages came back after reclaim.
- **The Repack's data is on the card, which was busy an eighth of the tour**, and tasks stood stalled on storage
  for 114.5 s of its 3,304.
- **The frame thread runs 0.57 to 0.62 instructions a cycle there against the desk's 1.27 to 1.50**, with 318,000
  cache misses a frame on vanilla, 335,000 on PBR and 558,000 on the Repack (the desk 60,000, 91,000 and 379,000).
  It runs 9.0 ms a frame on vanilla and 19.1 ms on the Repack, whose land frame is 27.3 ms and whose device zones
  sum to 26.8.
- **The frame thread makes 1.3 M write calls a vanilla tour for 58 MiB**, about forty bytes each and 1,566 a
  second, where the desk makes 10,026. The process holds two descriptors on the kernel's trace marker, a path the
  Vulkan driver's library names; which descriptor the writes go to was not traced (`ptrace` is refused there).
- **The card's clock stands at 1600 MHz in rooms and averages 1582 on land**, the package drawing 13.0 W on land
  and 14.7 W in rooms. Device memory stands at its budget on PBR, 6,010 MiB of 6,144, with 408 MiB of structures
  moved over the tour against the desk's 58.

## The AMD iGPU

- **A run there is a background task** (`.notes/ISSUES.md`): below-normal priority class, low I/O priority, memory
  priority 2.
- **The process's private memory outside its heaps follows the device's**: at a tour's end 1,795 MiB in such
  regions on vanilla, 5,745 on PBR and 4,081 on the Repack, where the device holds 1,536, 5,420 and 3,714 MiB at
  the most; on PBR 844 regions for 94 blocks. Of PBR's 9,086 MiB private at the most, 5,810 MiB
  was not resident with 19,945 MiB of the machine available, and the system paged 8,458 MiB in over 77,501 hard
  reads and 2,782 MiB out during the tour; vanilla 4,570 MiB private, 3,561 of it not resident.
- **The Repack ends at 18,816 MiB private, 15,963 of it not resident**, 14,681 MiB in the heaps' regions, with
  13,759 MiB of the machine available at the least: the system paged 20,517 MiB in over 1.2 M hard reads and
  19,790 MiB out during the tour. Its caches hold 7,062 MiB of a budget of 23,768 and loaded no model again.
- **Its host rows are twice the handheld's**: on vanilla's land the walk 4.85 ms against 2.27, placing 4.31
  against 2.02, the upload 4.07 against 1.84, the update 3.47 against 2.25; on the Repack's land the walk is
  11.58 ms at the median and 30.02 at the p99 against 5.10 and 9.76, the update 7.03 against 4.93. The busiest
  core ran at 52 to 59% of its nominal clock while 55% busy, the same after the process was raised to the normal
  class for the PBR tour's last three minutes. The record has no thread counters on Windows, so the clock is the
  system's and not the frame thread's.
- **`tlas` is its largest zone on land**, 3.25 ms on vanilla, 3.55 on PBR and 3.70 on the Repack, where the
  handheld's is 1.82, 2.00 and 1.57.

## The desk's bus

`nvidia-smi dmon`, a reading every two seconds beside the tours: about 0.7 MB a frame to the card on vanilla's and
PBR's land, 1.2 MB on the Repack's with 4.8 MB at the most, 0.36 MB in rooms, and 0.17 to 0.22 MB a frame back. A
reading is the card's own short window, so an upload's burst is under-read.

## Not measured

- A player's pace. A tour flies, and every figure of traffic here is a flight's: a walk changes wants more slowly.
- The uploads again on the AMD iGPU, and on the handheld's vanilla and PBR tours, flown before the count.
- The AMD iGPU at normal priority.
- What of a raise's bytes is a first raise by steps, level after level: the count holds only a level that had stood.
- A row that lost its tenant and took the same file again, which the count calls new.
- The process's counts over a tour on the AMD iGPU: one vanilla land leg flown there at `95498776aa` carries them,
  and its tours do not.
