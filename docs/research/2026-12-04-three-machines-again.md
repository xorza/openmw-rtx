# The three machines again — 2026-12-04

Every check, the benches and every content's whole tour on the desk, the handheld and the AMD iGPU at `a7dd0f5659`,
against `2026-12-03-tours-of-three-machines.md` at `54f89a32f1`. The desk ran the gate, `release test`,
`repeat --pairs=10`, `release noise`, the default suite and the tours; the two small machines `info`, `check`,
`check --suite=far`, the suite and the tours, through `./omw release remote`, which runs the harness's own verbs and
no test binary. Every step ended clean but the AMD iGPU's PBR legs under a profile whose data folders that machine
does not have; they were taken again under its own profile, which is the PBR stack.

## Tours

`./omw release tour --every=1`, 800x600 from 470x352 traced. The median over a kind's legs of a leg's median and of
its p99, and the tour's worst frame, ms; no tour met a fault, and the Repack's four refusals are the expected ones.

| machine | content | places | land | rooms | worst | measured, s |
|---|---|---|---|---|---|---|
| desk | vanilla | 93 | 1.93, 14.42 | 1.22, 1.55 | 90.9 | 78 |
| desk | PBR | 93 | 2.25, 15.24 | 1.37, 1.79 | 69.5 | 91 |
| desk | Repack | 155 | 3.78, 28.71 | 2.02, 2.62 | 256.5 | 504 |
| handheld | vanilla | 93 | 24.21, 79.00 | 13.91, 18.17 | 159.9 | 840 |
| handheld | PBR | 93 | 28.35, 90.45 | 16.66, 20.49 | 174.8 | 969 |
| handheld | Repack | 155 | 27.10, 99.87 | 15.95, 21.39 | 733.4 | 2747 |
| AMD iGPU | vanilla | 93 | 24.47, 79.03 | 13.23, 22.28 | 181.3 | 860 |
| AMD iGPU | PBR | 93 | 27.19, 86.83 | 15.61, 24.31 | 204.1 | 971 |
| AMD iGPU | Repack | 155 | 32.68, 112.46 | 15.06, 31.54 | 586.2 | 3300 |

Every median stands within 3.6% of the third's and every p99 within 7.7%; the worst frames move as single frames do.

**The AMD iGPU's tours, flown at an interactive program's priority** (`b6aa5550ec`) where the third's ran as a
background task, stand where they stood: the land's median 24.47, 27.19 and 32.68 ms against 24.94, 28.21 and
32.95. Its host rows on land, a leg's median, ms, with the handheld's beside them:

| row | AMD iGPU: vanilla, PBR, Repack | handheld: vanilla, PBR, Repack |
|---|---|---|
| walk | 4.90, 3.97, 11.05 | 2.41, 2.40, 5.09 |
| update | 3.36, 3.04, 6.84 | 2.37, 2.46, 4.92 |
| upload | 4.01, 5.07, 2.02 | 1.81, 2.52, 2.06 |
| `tlas` | 3.67, 4.16, 3.46 | 2.14, 2.40, 1.61 |

The walk's 11.05 ms on the Repack and `tlas` at 3.46 to 4.16 ms are the machine's and not the task's class.

## Uploads and reads over a tour

MiB; `again` is `ResidencyReport::mBytesUploadedAgain`.

| machine | content | uploaded | of it again | texel reads, their bytes | read from storage | the arena at most | its cap at the least |
|---|---|---|---|---|---|---|---|
| desk | vanilla | 348 | 276, 79% | 21901, 447 | 0 | 448 | 13303 |
| desk | PBR | 38749 | 32451, 84% | 21241, 20085 | 3 | 4992 | 13180 |
| desk | Repack | 28847 | 16770, 58% | 101322, 38687 | 7 | 1744 | 12780 |
| handheld | vanilla | 412 | 325, 79% | 21745, 443 | 875 | 1216 | 5126 |
| handheld | PBR | 39930 | 33408, 84% | 21033, 19681 | 19179 | 5056 | 4998 |
| handheld | Repack | 29199 | 17411, 60% | 98185, 37496 | 18049 | 3152 | 3152 |
| AMD iGPU | vanilla | 314 | 248, 79% | 21690, 442 | not counted | 768 | 10546 |
| AMD iGPU | PBR | 36440 | 30173, 83% | 21042, 19637 | not counted | 4588 | 10418 |
| AMD iGPU | Repack | 28752 | 16718, 58% | 99552, 37520 | not counted | 2256 | 9903 |

The share that comes again is the content's and no machine's: 79%, 83 to 84% and 58 to 60% on all three. What
became of it is in `2026-12-04-textures-raised-again.md`.

## The default suite

`./omw release bench --window=false`, a warm-up leg and then three on the desk and the handheld and two on the AMD
iGPU; the median over the legs of a place's frame median and p99, ms. The desk at 1920x1080 over 1200 frames, the
handheld at 1280x800 over 300 with its clock held, the AMD iGPU at 1280x720 over 200.

| content | place | desk | handheld | AMD iGPU |
|---|---|---|---|---|
| vanilla | ship | 5.57, 6.59 | 82.68, 89.82 | 54.35, 64.68 |
| vanilla | ship-dawn | 5.90, 6.35 | 98.20, 107.37 | 62.44, 69.67 |
| vanilla | guild | 5.02, 5.34 | 52.77, 53.62 | 41.11, 45.80 |
| PBR | ship | 6.71, 7.75 | 95.27, 103.01 | 61.10, 69.48 |
| PBR | ship-dawn | 7.14, 7.79 | 113.18, 123.92 | 70.41, 80.03 |
| PBR | guild | 6.17, 6.74 | 63.93, 65.18 | 46.60, 52.55 |
| Repack | ship | 7.70, 8.43 | 105.42, 111.00 | 79.54, 100.47 |
| Repack | ship-dawn | 7.81, 8.45 | 120.90, 136.98 | 94.69, 118.49 |
| Repack | guild | 6.02, 7.24 | 70.86, 73.41 | 54.65, 60.26 |

- **The handheld and the AMD iGPU's vanilla and PBR stand within 1% of `.notes/PERF.md`'s last figures**
  (`2026-12-03-resolve-order-registers.md`): the handheld's ship 82.68, 95.27 and 105.42 against 82.71, 95.35 and
  105.59, the AMD iGPU's 54.35 and 61.10 against 54.26 and 60.57.
- **The AMD iGPU's Repack stands 19 to 20% over them outdoors and where it stood indoors**: the ship 79.54 against
  66.77, the ship at dawn 94.69 against 78.75, the guild 54.65 against 54.64, the three legs within 0.4% of each
  other. The card's zones sum to 78.2 and 90.3 ms there, so the time is the card's, under a host whose update and
  walk take 17 ms each outdoors and 5 and 1.5 in the guild. The two are of two profiles of the Repack on that
  machine, the earlier one without the grass these ran with: 38,677 instances at the ship against 68,870
  (`2026-12-04-the-amd-igpus-repack-outdoors.md`).

## The desk's checks

The gate clean; `release test` passed; `repeat --pairs=10` identical over every pair; `release noise` every frame as
clean as sixteen averaged at each place of its suite.
