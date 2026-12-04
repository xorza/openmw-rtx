# Textures raised again — 2026-12-04

Why 84% of a PBR tour's uploads were for a level the texture had already stood at
(`2026-12-04-three-machines-again.md`), and what two changes to `Rtx::Residency` and `Rtx::ResidencyPlan` made of
it. Everything here is the desk's unless a row names another machine, at `a7dd0f5659` and with the change on top of
it; MiB throughout. `uploaded` and `again` are `ResidencyReport::mBytesUploaded` and `mBytesUploadedAgain` summed
over a run's places, and the file reads are the feed's, the last value of a run's count.

## Two causes

- **A first want was held as a fall.** `TexturePlanRow::mWanted` starts at level 0 and a texture nobody asks reads
  as level 0 (`TextureTable::getWant`), so a row's first want, and one that came after nobody asked, was a fall
  from level 0, held half a second (`Residency::sWantHold`), and the plan gave the row level 0 meanwhile: the whole
  chain read and uploaded, and lowered half a second on.
- **A want that fell lowered the texture whatever room there was.** A demanded texture standing finer than its want
  came down to it once the fall had stood, and every later rise read the file and uploaded the levels again.

## A walk at a player's pace

The PBR tour's first four land legs, `tour --legs=1-4 --every=1 --speed=<units a second>`, a frame a sixtieth of a
game second. A tour flies at 12,000 and a run is about 500.

| speed | uploaded | of it again | a game second | upload p99, ms |
|---|---|---|---|---|
| 500 | 8057 | 5410, 67% | 4.0 | 0.60 |
| 2,000 | 8006 | 5416, 68% | 15.8 | 1.31 |
| 12,000 | 7247 | 4646, 64% | 79.2 | 2.36 |

The same bytes over the same ground at any pace: a tour overstates the rate and not the amount. A player crossing
those cells at a run pays what the flight pays.

## The two causes apart

The same four legs at 12,000 under a throwaway build with a switch for each change, and its counters over the whole
process, loads included.

| | uploaded | again | file reads, their MiB | textures at the end | upload p99, ms | process: uploaded | of it finer than anything asked |
|---|---|---|---|---|---|---|---|
| as it was | 7249 | 4648 | 3941, 4003 | 3435 | 2.24 | 10931 | 2339, in 2908 uploads |
| a first want at once | 4920 | 3501 | 3739, 3903 | 3435 | 2.11 | 8601 | 6 |
| levels kept | 2601 | 0 | 1898, 1941 | 5695 | 2.22 | 5870 | 1992 |
| both | 1426 | 0 | 2401, 2238 | 4657 | 1.52 | 4796 | 0 |

At 500 a first want at once alone leaves 5747 uploaded and 4211 again; both leave 1542 and none.

## Whole tours under the switches

| content | | uploaded | again | land, rooms | file reads, their MiB | textures at most | arena at most | land's upload: median, p99, ms |
|---|---|---|---|---|---|---|---|---|
| PBR | as it was | 38749 | 32451, 84% | 28068, 10337 | 21241, 20085 | 3960 | 4992 | 0.65, 2.30 |
| PBR | a first want at once | 24921 | 21111, 85% | 21584, 3099 | 17243, 16915 | 4004 | 4992 | 0.65, 2.08 |
| PBR | both | 3679 | 0 | 3134, 454 | 5656, 5217 | 7510 | 8320 | 0.63, 1.30 |
| Repack | as it was | 28847 | 16770, 58% | 22879, 5570 | 101322, 38687 | 1013 | 1744 | 0.64, 1.53 |
| Repack | a first want at once | 15314 | 8656, 57% | 13536, 1490 | 84733, 33386 | 1011 | 1733 | 0.63, 1.27 |
| Repack | both | 6509 | 0 | 5730, 572 | 48574, 19006 | 1396 | 2117 | 0.62, 1.21 |

The first want was most of a room's uploads, 10.1 GiB of the PBR tour's falling to 3.0; the lowering was most of the
land's. Over the PBR tour with both, 27 MiB of the process's 10,714 were still for a level finer than anything
asked, in 12 uploads; with the first want alone 279 MiB in 206.

## The change as it stands

A fall that lowers nothing taken at once (`Residency::takeWant`), and what a demanded texture stands finer than its
plan kept in the cache's share (`ResidencyPlan::keepCache`), the most protected and the most lately wanted first.
The caps are the least of each tour: 13,179 to 13,309 MiB on vanilla and PBR, 12,787 on the Repack.

| content | | uploaded | again | file reads, their MiB | textures at most | arena at most | land: median, p99, ms | rooms | land's upload: median, p99 | worst frame |
|---|---|---|---|---|---|---|---|---|---|---|
| vanilla | before | 348 | 276 | 21901, 447 | 118 | 448 | 1.93, 14.42 | 1.22, 1.55 | 0.48, 0.98 | 90.9 |
| vanilla | after | 45 | 0 | 5512, 133 | 140 | 448 | 1.86, 13.46 | 1.17, 1.46 | 0.49, 0.97 | 88.1 |
| PBR | before | 38749 | 32451 | 21241, 20085 | 3960 | 4992 | 2.25, 15.24 | 1.37, 1.79 | 0.65, 2.30 | 69.5 |
| PBR | after | 3696 | 0 | 5659, 5225 | 7523 | 8320 | 2.16, 15.25 | 1.35, 1.68 | 0.74, 1.37 | 92.1 |
| Repack | before | 28847 | 16770 | 101322, 38687 | 1013 | 1744 | 3.78, 28.71 | 2.02, 2.62 | 0.64, 1.53 | 256.5 |
| Repack | after | 6532 | 0 | 48571, 18973 | 1428 | 2117 | 3.75, 28.96 | 2.00, 2.60 | 0.66, 1.22 | 273.7 |

No tour met a fault, and none stood a texture below its want or starved one. The four legs of the walk: 1542
uploaded at 500 and 1429 at 12,000, none again, against 8057 and 7249.

**Doors**, `release bench` on PBR over the ship, the mages' guild and the ship again at dawn, a place's uploads:

| place | before | of it again | after | of it again |
|---|---|---|---|---|
| ship | 1863.9 | 552.9 | 1143.7 | 0 |
| guild | 454.1 | 0 | 168.8 | 0 |
| ship again | 85.1 | 73.3 | 11.8 | 0 |

**The picture does not move**: `release shot --views=all --map --upscaler=off` against the commit's, every picture
judged the same, and `repeat --pairs=10` identical over every pair.

## The worst frames

The PBR tour's worst frame, 69.5 ms before and 92.1 after, is a cell change in the game's update on leg 12, and its
second worst one on leg 11. The two legs alone, `tour --legs=11-12 --every=1`, three flights a side, the frame's ms:

| pace | leg | at the commit | under the change |
|---|---|---|---|
| 12,000 | 12 | 67.3, 88.1, 90.3 | 68.0, 88.0, 90.2 |
| 12,000 | 11 | 33.0, 32.0, 31.8 | 42.0, 42.4, 60.5 |
| 500 | 12 | 17.2, 16.4, 17.3 | 18.4, 16.8, 16.7 |
| 500 | 11 | 20.8, 20.7, 22.0 | 25.6, 21.5, 22.4 |

- **Leg 12's is a flight's and not the change's**: the same three values on both sides.
- **Leg 11 has one frame at a flight's pace that the change lengthens**, 42 to 61 ms against at most 33, led by the
  game's update and arriving no mesh. The leg takes 4.84 s of the wall under the change against 5.03, and
  vanilla's tour, which uploads next to nothing, paid 62.3 ms on that leg before the change; whether the frame is
  the cell preloader given less time was not measured.
- **At a player's pace neither leg moves**: the legs' p99 2.56 to 2.72 ms under the change against 2.63 to 2.79.

## The handheld

Its three tours again under the change, against the morning's (`2026-12-04-three-machines-again.md`). Its arena
stands at its cap on PBR, so there the kept levels are what the cap takes first.

| content | | uploaded | again | copied | read from storage, GiB | textures at most | arena at most, cap at the least | land: median, p99, ms | land's upload: median, p99 | worst frame |
|---|---|---|---|---|---|---|---|---|---|---|
| vanilla | before | 412 | 325 | 113 | 0.85 | 141 | 1216, 5126 | 24.21, 79.00 | 1.81, 3.85 | 159.9 |
| vanilla | after | 58 | 0 | 62 | 1.16 | 165 | 1280, 5126 | 24.13, 79.24 | 1.89, 3.87 | 157.0 |
| PBR | before | 39930 | 33408 | 1585 | 18.73 | 3961 | 5056, 4998 | 28.35, 90.45 | 2.52, 7.39 | 174.8 |
| PBR | after | 11931 | 3800 | 8648 | 14.72 | 4224 | 5184, 5062 | 28.35, 92.43 | 2.53, 6.31 | 183.3 |
| Repack | before | 29199 | 17411 | 443 | 17.63 | 1050 | 3152, 3152 | 27.10, 99.87 | 2.06, 4.58 | 733.4 |
| Repack | after | 6656 | 0 | 433 | 14.92 | 1524 | 3525, 3411 | 27.14, 100.33 | 2.08, 3.94 | 330.7 |

No tour met a fault, stood a texture below its want or starved one. Under a full arena a kept level goes by a copy
on the card, 8.4 GiB of them over the PBR tour against 1.5, and 3.7 GiB still come again as an upload, a third of
what is uploaded; the frame does not move for either. The Repack, whose textures leave the arena room, uploads
nothing again on the handheld as on the desk.
