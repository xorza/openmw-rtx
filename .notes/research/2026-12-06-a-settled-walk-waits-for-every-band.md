# A settled walk that waits for every band

2026-12-06. A settled walk waited for the nearest read the eye's band lacked and then adopted the nearest read of
any band, so a predicted band's cell, and a read kept past the band, were adopted on whichever frame the reader had
them by. The table now gives back a read no band wants, and the walk waits for the nearest read any band lacks
(`CellTable::retarget`, `findOwed`). Asked: what does the wait cost a settled frame?

**Measured**: `omw release bench --views=island-crossing`, the release build on the desk, the crossing's 597 frames,
two runs each way back to back after a warm-up, in milliseconds a frame.

| | median | p95 | p99 | worst |
|---|---|---|---|---|
| the frame, the eye's band alone | 4.47, 4.46 | 5.90, 5.98 | 15.95, 17.46 | 23.59, 23.82 |
| the frame, every band | 4.54, 4.51 | 6.30, 6.22 | 16.40, 18.67 | 23.67, 26.35 |
| the walk, the eye's band alone | 0.44, 0.45 | | 0.91, 0.99 | 1.53, 1.27 |
| the walk, every band | 0.48, 0.47 | | 1.57, 1.75 | 9.33, 9.44 |

**The wait is the walk's worst frame, 9 ms where it was 1.5, and under a tenth of a millisecond of its median.** A
predicted band's cell is waited for where it was taken as it came, a cell a frame. The frame's 99th percentile is the
game's update either way, 12 to 15 ms of it, and moved inside the spread of two runs.

**A run that is not settled waits for nothing, as before**: the game, a tour and the `streaming` suite, which is what
times the streaming path (`files/rtx/benches.cfg`).
