# The sprite list outgrown at a cell's arrival — 2026-12-05

The one long frame of the sprites' composite on a tour's second leg, `22,-12`
(`2026-12-05-tours-of-the-desk-and-the-handheld.md`), on the desk and the handheld, at `09532d52b1` and with the
sizing rule that came of it. `./omw release tour --every=1`, 800x600 from 470x352 traced, 660 sprite tiles; a
temporary trace of every bin's sprites, report and capacity, not kept.

## What the frame is

- **Every flight has it**: `puffs` 87.6 to 97.5 ms on the handheld's four flights of the leg against a median of 0.55,
  with `trace` at 23.4 to 30.2 against 2.4, and 4.5 to 5.1 ms on the desk's against 0.04.
- **It is two frames, the two after a change of cells**: the change, 18.4 ms of `update` on the desk, brings the bin
  4,404 sprites of 34 emitters where the frame before held 1,673 of 5. The two copies of the list, one a frame in
  flight, had room for 2,006 and 2,172 entries, twice what each last reported, and the bins came to 4,153 and 3,705.
  The tiles past the room walk every sprite (`SPRITE_TILE_UNBINNED`), in the composite and in the trace, until each
  copy's own report lands two frames on.
- **The rain itself never outgrows it**: its sprites come 43 a frame, 526 to 1,674 over 27 frames, and twice the
  last report holds them.
- **The share of the tiles a sprite is given before a report was never given**: a copy's first report lands on a
  frame with no sprite, after which the rule gave twice the report alone, so a flight's first sprites, 26 on
  vanilla, met a list of no entries.

## Over two whole tours on the desk

| content | bins with a report | outgrown | incidents | `puffs` frames over ten medians and 1 ms |
|---|---|---|---|---|
| vanilla | 53,291 | 8 | 7 | 9, 18.5 ms between them |
| Repack | 118,971 | 11 | 10 | 205, 351.4 ms between them |

- **On the Repack the long frames are not the list's**: eleven bins outgrown against 205 frames, the rest sprites
  binned whole. An incident is a run of outgrown bins, a second apart from the next.
- **A bin comes to 0.60 entries a sprite at the median on vanilla and 0.82 on the Repack**, 43 at the 99th
  percentile and 52 to 55 at the most, of 660 tiles.

## Sizing rules replayed against the traced needs

A bin's need does not depend on its capacity, so a rule is replayed exactly; the replay of the rule that ran gave
the traced capacity on every bin.

| rule | vanilla: outgrown, most capacity | Repack: outgrown, most capacity |
|---|---|---|
| twice the last report | 8, 282 KiB | 11, 300 KiB |
| and a 64th of the tiles a sprite the report did not count | 0, 282 KiB | 0, 399 KiB |
| and a 16th | 0, 475 KiB | 0, 1,350 KiB |
| a 64th of the tiles every sprite, every frame | 0, 308 KiB | 0, 442 KiB |
| four tiles every sprite, every frame | 0, 282 KiB | 1, 300 KiB |
| one tile every sprite, every frame | 2, 282 KiB | 8, 300 KiB |

The share is of the tiles, so a capacity it gave is 49 times these at 3840x2160 traced.

## With the rule

Twice the last report to land, and a 64th of the tiles for every sprite that report did not count.

| machine | leg 2 | frame: median, p99, worst | `puffs`: median, worst | `trace`: worst | `finish`: worst |
|---|---|---|---|---|---|
| desk | before | 1.79, 14.34, 27.9 | 0.036, 4.50 | 0.98 | 4.8 |
| desk | with it | 1.77, 13.72, 27.0 | 0.035, 0.52 | 0.54 | 1.6 |
| handheld | before | 22.97, 83.55, 152.1 | 0.553, 87.61 | 23.44 | 133.6 |
| handheld | with it | 23.19, 82.58, 109.3 | 0.550, 5.02 | 5.23 | 30.2 |

- **The handheld's worst frame of the leg is then a change of cells**, 109.3 ms led by `update` at 86.6.
- **Over vanilla's whole tour on the desk no bin is outgrown**, of 54,432 with a report, the list at 72,204 entries
  at the most, 282 KiB, as replayed; `puffs`' worst frame of any place is 1.12 ms where it was 4.79, and the land's
  median 1.94 ms where it was 1.95.

## What others keep

Nanite sizes its cluster lists once, from a budget (`r.Nanite.MaxCandidateClusters`, 16,777,216 by default), and a
frame past it draws wrong, warning with its high-water mark
([Epic's forum](https://forums.unrealengine.com/t/nanite-candidate-cluster-buffer-overflow-detected/1267638)). The
list here at its cap is 64 MB a copy, and a frame past its room draws right.
