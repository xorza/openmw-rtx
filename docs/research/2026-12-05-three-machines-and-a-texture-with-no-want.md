# Three machines, and a texture with no want — 2026-12-05

Every content's whole tour on the desk, the handheld and the AMD iGPU, each flown twice at `961a498710` over the
stores the flights before had left, against `2026-12-05-tours-of-the-desk-and-the-handheld.md`. Then the same tours
over a texture's want held as nothing where nothing asks it (`docs/architecture.md`, "A texture stands from the level
its nearest user asks"), and what the flights showed of the navigator's tile store on the way. No tour met a fault,
and the Repack's four refusals are the expected ones. The AMD iGPU's flights are a Remote Desktop session's, which a
record's header says (`"session": "remote"`), and none of its frame times is one to quote.

## Tours

`./omw release tour --every=1`, 800x600 from 470x352 traced. The median over a kind's legs of a leg's median and of
its p99, and the tour's worst frame, ms.

| machine | content | flight | land | rooms | worst | measured, s |
|---|---|---|---|---|---|---|
| desk | vanilla | second | 1.96, 15.15 | 1.23, 1.76 | 37.7 | 79 |
| desk | PBR | second | 2.25, 16.04 | 1.37, 1.98 | 39.5 | 89 |
| desk | Repack | second | 3.96, 28.76 | 1.98, 2.73 | 260.4 | 512 |
| handheld | vanilla | second | 24.16, 79.06 | 13.93, 17.90 | 140.3 | 838 |
| handheld | PBR | second | 28.10, 90.91 | 16.56, 20.60 | 177.8 | 966 |
| handheld | Repack | second | 27.14, 100.06 | 15.77, 21.42 | 413.2 | 2745 |
| AMD iGPU | vanilla | second | 26.97, 81.62 | 16.52, 23.36 | 138.4 | 970 |
| AMD iGPU | PBR | second | 30.97, 92.26 | 18.85, 25.58 | 196.5 | 1099 |
| AMD iGPU | Repack | second | 35.43, 120.80 | 21.64, 31.43 | 789.6 | 3690 |
| desk | vanilla | first | 1.93, 14.05 | 1.19, 1.57 | 39.1 | 77 |
| desk | PBR | first | 2.19, 15.01 | 1.33, 1.85 | 38.1 | 87 |
| desk | Repack | first | 3.93, 28.94 | 2.05, 2.73 | 263.1 | 507 |
| handheld | vanilla | first | 24.13, 78.72 | 13.84, 17.94 | 144.3 | 837 |
| handheld | PBR | first | 28.08, 91.70 | 16.54, 21.33 | 175.9 | 963 |
| handheld | Repack | first | 27.18, 96.28 | 16.00, 22.23 | 468.6 | 2750 |
| AMD iGPU | vanilla | first | 26.90, 81.34 | 16.66, 23.70 | 140.5 | 969 |
| AMD iGPU | PBR | first | 30.95, 89.42 | 18.82, 25.30 | 156.1 | 1091 |
| AMD iGPU | Repack | first | 35.12, 113.89 | 21.86, 31.77 | 744.0 | 3656 |

- **The desk and the handheld stand where the last note's second flights stood**: every land median within 1% but
  the desk's Repack, 3.93 and 3.96 ms against 4.12, the desk's rooms within 0.12 ms and the handheld's within 0.09.
- **The desk's Repack land is not one figure at one commit**: five whole flights in the order flown gave 3.93, 3.96,
  4.12, 4.05 and 4.14 ms at the median, the frame thread at 1.33, 1.32, 1.29 and 1.28 instructions a cycle over the
  first four, while the tiles a flight read from the navigator's store rose from 320,932 to 355,999, 384,648, 407,305
  and 422,993. Its vanilla stood at 1.93 to 1.97 ms over the same five.

## What leads a long frame

A flight's frames over three of their leg's medians, by the row that leads them, and the worst of each, ms.

| machine | content | flight | `update` | `finish` | others |
|---|---|---|---|---|---|
| desk | vanilla | second | 152, 38 | none | none |
| desk | PBR | second | 190, 40 | none | none |
| desk | Repack | second | 1456, 260 | none | `place` 1, 24 |
| handheld | vanilla | second | 600, 140 | 675, 60 | `place` 1, 26 |
| handheld | PBR | second | 579, 178 | 709, 74 | `place` 6, 53 |
| handheld | Repack | second | 1898, 413 | 2114, 111 | `walk` 6, 56; `place` 8, 51 |
| AMD iGPU | vanilla | second | 1168, 138 | 379, 58 | `place` 1405, 79; `walk` 238, 62 |
| AMD iGPU | PBR | second | 843, 196 | 398, 91 | `place` 1862, 82; `walk` 99, 72 |
| AMD iGPU | Repack | second | 5838, 560 | 43, 155 | `walk` 2284, 164; `place` 1188, 104; `interface` 1, 790 |

- **The AMD iGPU's worst frame is one crossing under the loading screen, on both flights**: frame 453 of the
  Repack's leg 39, `-16,8`, loading three cells, 744.0 and 789.6 ms, `interface` 364 and 430 ms of it and `update`
  321 and 299, on flights that handed 70,359 and 57,807 tiles to the navigator's store.

## The handheld's card

A second flight's zones on land, a leg's median, ms, over the legs a zone ran on.

| content | `puffs` | `trace` | `tlas` | `direct` | `air` | `bounce` | `waves` | `upscale` |
|---|---|---|---|---|---|---|---|---|
| vanilla | 3.25 | 2.76 | 2.14 | 2.04 | 1.99 | 1.75 | 1.53 | 1.27 |
| PBR | 3.45 | 3.21 | 2.40 | 3.12 | 2.07 | 2.64 | 1.53 | 1.27 |
| Repack | 2.58 | 3.68 | 1.62 | 2.34 | 2.38 | 2.49 | 1.55 | 1.28 |

- **`puffs` under a weather that falls**, the median over that weather's legs of a leg's median and the largest p99
  among them: on vanilla 4.89 and 8.1 ms under snow, 5.13 and 10.2 under a blizzard, 3.86 and 14.6 under an ash storm
  and 4.62 and 10.6 under blight; on the Repack 5.07 and 12.7, 5.74 and 18.5, 3.88 and 18.8, and 5.35 and 21.0.
- **`waves` runs on every land leg and in 27 of vanilla's 74 rooms and 40 of the Repack's 99**, at 1.52 to 1.55 ms,
  of rooms whose frame is 14.05 and 16.62 ms. The desk's is 0.06 ms.
- **The frame thread on land**: 15.0 and 29.1 million instructions a frame on vanilla and the Repack at 0.55 and 0.54
  a cycle, against the desk's 15.1 and 31.4 million at 1.42 and 1.32. The walk is 2.45 and 5.01 ms of the handheld's
  frame and 0.37 and 0.86 of the desk's; `upload` 1.91 and 2.07 against 0.52 and 0.69, the handheld's over 539 and
  600 KiB of buffers a frame.

## Uploads and reads

MiB; `again` is `ResidencyReport::mBytesUploadedAgain`. The AMD iGPU's storage is not read by a record.

| machine | content | flight | uploaded | of it again | copied | texel reads, their bytes | read from storage | the arena at most | tiles read, handed to the store |
|---|---|---|---|---|---|---|---|---|---|
| desk | vanilla | second | 99 | 0 | 1 | 5531, 133 | 0 | 448 | 129961, 1961 |
| desk | PBR | second | 10774 | 0 | 909 | 5712, 5238 | 387 | 8320 | 131922, 2333 |
| desk | Repack | second | 11818 | 0 | 368 | 47140, 18492 | 5 | 2117 | 355999, 31957 |
| handheld | vanilla | second | 124 | 0 | 85 | 5542, 134 | 1154 | 1280 | 152916, 259 |
| handheld | PBR | second | 23452 | 4518, 19% | 11283 | 11137, 10571 | 16041 | 5120 | 153251, 156 |
| handheld | Repack | second | 12079 | 0 | 494 | 46436, 18395 | 15878 | 3511 | 436729, 49722 |
| AMD iGPU | vanilla | second | 90 | 0 | 44 | 5545, 133 | | 768 | 100038, 7573 |
| AMD iGPU | PBR | second | 9857 | 0 | 800 | 5709, 5247 | | 8044 | 107741, 7080 |
| AMD iGPU | Repack | second | 11835 | 0 | 583 | 47177, 18535 | | 2693 | 306029, 57807 |

- **The handheld's Repack flight ends with 6.2 GiB anonymous and 1.3 GiB swapped out**, 1.8 GiB at the most, 0.9 GiB
  of it read back in and 7.1 s stalled on memory over the flight; the first flight 5.8 and 1.7 GiB, 0.4 GiB and
  8.8 s. The desk's ends at 8.5 GiB.
- **A Repack flight still hands the store tens of thousands of tiles**: the desk's 39,356, 31,957, 25,820, 19,398
  and 15,522 over five flights in a row, the handheld's 97,598 and 49,722 and the AMD iGPU's 70,359 and 57,807.

## A texture with no want

A texture nothing asks read as wanting level 0, so one that stood at a level, was left unasked and was asked again
coarser than it stood took that ask as a fall from 0 and held it `Residency::sWantHold`, planned whole meanwhile.
With the want held as nothing where nothing asks, and a want that follows none taken as it is, the same tours, each
flown twice a side.

| machine | content | | uploaded | of it again | copied | texel reads, their bytes | land |
|---|---|---|---|---|---|---|---|
| handheld | PBR | before | 23020, 23452 | 4117, 4518 | 10670, 11283 | 11123, 11137; 10512, 10571 | 28.08, 91.70; 28.10, 90.91 |
| handheld | PBR | after | 22183, 22086 | 3727, 3569 | 10618, 11527 | 10710, 10730; 10155, 10179 | 28.08, 90.86; 28.19, 91.10 |
| desk | vanilla | before | 99.2, 99.0 | 0, 0 | 2, 1 | 5540, 5531; 133.1, 133.0 | 1.93, 14.05; 1.96, 15.15 |
| desk | vanilla | after | 99.4, 99.2 | 0, 0 | 3, 1 | 5524, 5537; 133.4, 133.4 | 1.95, 14.66; 1.97, 14.55 |
| desk | PBR | before | 10746, 10774 | 0, 0 | 840, 909 | 5695, 5712; 5211, 5238 | 2.19, 15.01; 2.25, 16.04 |
| desk | PBR | after | 10729, 10693 | 0, 0 | 920, 827 | 5692, 5675; 5220, 5211 | 2.19, 15.64; 2.19, 15.84 |
| desk | Repack | before | 11876, 11818 | 0, 0 | 411, 368 | 47271, 47140; 18556, 18492 | 3.93, 28.94; 3.96, 28.76 |
| desk | Repack | after | 11846, 11878 | 0, 0 | 307, 354 | 47220, 47227; 18542, 18547 | 4.12, 30.53; 4.05, 29.80 |

- **Under the arena's cap it is a twentieth of a flight's uploads**: the handheld's PBR flight uploads 1,100 MiB
  less at the mean of two flights, 4.7%, of which 670 MiB is what it uploaded again, 15% of that, and reads 410
  texel reads and 375 MiB less from its files. The last note's two flights uploaded 4,165 and 4,351 MiB again. What
  it copies and its frames did not move.
- **Where the arena has room it moves nothing**: the desk's three contents stand within the spread of two flights in
  every count. Its Repack's land is the figure above that moves by itself; flown again without the change after
  those two, it gave 4.14 ms.
- **The handheld's vanilla and Repack were not flown over it**, both with nothing uploaded again before it.

## A crossing over the navigator's tile store

Vanilla's legs 11 and 12, `-26,15` and `15,18`, on the desk, in the order flown: whole flights, then the two legs
alone (`tour --legs=11,12`). The legs' worst frame, led by `update`, ms, and the tiles a leg read from the store.

| flight | leg 11, worst | its tiles read | leg 12, worst | its tiles read |
|---|---|---|---|---|
| whole, the round's first | 24.6 | 9753 | 20.0 | 9070 |
| whole, its second | 27.2 | 10271 | 20.6 | 9320 |
| whole, a third | 44.6 | 10677 | 268.8 | 9588 |
| whole, a fourth | 66.1 | 11113 | 91.6 | 10171 |
| whole, a fifth | 63.4 | 11675 | 90.9 | 11023 |
| the legs alone, six times | 59.9 to 81.8 | 12113 to 12485 | 67.8 to 90.6 | 10400 to 11123 |
| the legs alone over an empty store | 348.0 | 0 | 326.0 | 0 |
| over the store that flight left | 30.9 | 3321 | 33.7 | 2809 |
| and over that one | 23.9 | 4096 | 26.0 | 3534 |
| over that content store, the full tile store in its place, twice | 61.0, 81.1 | 12521, 12536 | 68.4, 68.0 | 11173, 11230 |

- **The long frame follows the tile store and nothing else that was varied**: it stands at `961a498710` and at the
  head, with the want's change and without, and goes with the store and returns with it. The store held 2.4 GiB in
  585,000 files when the frame was first seen and 600,385 files at the round's end.
- **The frame thread waits and a worker builds**: under `perf record` over leg 12's 68 ms frame the frame thread
  holds 8 ms of samples, and one navigator worker is in `prepareNavMeshTileData` under
  `AsyncNavMeshUpdater::processInitialJob` for the whole of it, which is where a tile over what moved is made, read
  from no store and handed to none.
- **Why a fuller store lengthens that wait was not found.**
