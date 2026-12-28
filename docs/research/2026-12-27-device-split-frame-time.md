# The device's split costs no frame time — 2026-12-27

`Device` was split into the parts that own its jobs, and burying memory now takes the allocator's lock beside the
graveyard's. The branch was held against the commit before the split, the shaders of both the same.

## Method

`./omw release remote <host> bench`, `default` and `streaming`, three legs a side turn about after a warm-up a side, each
side a tree and a build of its own. The handheld (AMD, RADV, its clock held) at 1280x800 over 300 frames; the AMD iGPU
(AMD's Windows driver) at 1280x720 over 200. Medians of the three legs.

## What was found

| place | handheld, median | p99 | AMD iGPU, median | p99 |
|---|---|---|---|---|
| `seyda-neen-ship` | 82.73 → 82.77 ms | 88.07 → 88.10 | 67.04 → 67.24 ms | 82.99 → 82.17 |
| `seyda-neen-ship-dawn` | 97.65 → 97.70 | 106.62 → 106.64 | 77.18 → 77.44 | 93.81 → 94.94 |
| `balmora-mages-guild` | 52.84 → 52.84 | 53.83 → 53.85 | 53.02 → 53.05 | 63.99 → 63.31 |
| `island-crossing` | 46.99 → 46.93 | 117.05 → 117.10 | 55.77 → 56.28 | 178.24 → 171.24 |

- **Every median frame is inside its own legs' spread.** The handheld's frame thread runs the same instructions a frame
  within 0.2%, a figure no other work on the machine moves.
- **The AMD iGPU's walk outdoors read 8.5% longer, its legs apart, and it was not the change.** The new commit built in
  the other side's clone walked in 5.02 ms, as the old one had there (5.01), and the clone that read 5.44 read 4.90 with
  the same commit an hour on. A host row's shift between two builds there is held against one commit in both.
