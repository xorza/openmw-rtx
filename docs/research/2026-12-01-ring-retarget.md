# The ring's retarget, at a reach of thirty cells

2026-12-01. The cell ring retargeted its table on every frame the eye had moved at all, its height included: every
record of the band relaxed, the band's cells walked for the ones not held, and the records sorted, under the monitor
the reader files through. Asked: does it show?

**Measured**: `omw profile --views=island-crossing --distant-cells=30`, the release build on the desk, 1,200 frames of
the crossing at 12,000 units a second, the eye moving on every one. Shares are of every sample of the process, the
frame's thread and the workers'.

| | share |
|---|---|
| `RtxRenderer::drawFrame` | 19.87% |
| `CellStreamer::walkRings` | 11.00% |
| `CellTable::retarget` | 5.56% |
| of it, the band's cells walked | 2.46% |
| of it, the sort | 2.52% |
| `CellPlacer::place` | 3.08% |

**The retarget is half the ring's walk and over a quarter of the frame's thread.** The walk's median was 1.41 ms a
frame, 2.76 at the 99th, of a frame of 4.34. Nothing of a held cell let go shows beside it: over nineteen crossings
no function of the placer's drops reaches the report.

**The bands following at an eighth of a cell halve the walk's median.** `omw release bench --views=island-crossing
--distant-cells=30`, two runs each way back to back after a warm-up, the walk in milliseconds a frame:

| | median | mean | p95 | p99 | best | worst |
|---|---|---|---|---|---|---|
| every frame | 1.47, 1.50 | 1.51, 1.55 | 1.91, 1.98 | 2.20, 2.36 | 1.12, 1.15 | 2.69, 2.92 |
| at an eighth of a cell | 0.74, 0.93 | 0.90, 1.06 | 1.75, 2.12 | 2.13, 2.48 | 0.37, 0.38 | 2.30, 3.29 |

The eye crosses an eighth of a cell every fifth frame of this run, and the frames that retarget are the 95th
percentile's. The frame's own median stood at 4.4 to 4.5 ms either way. **The eye alone held gave nothing**: the game
predicts from where the player is, so each predicted centre moved on every frame too and every target differed; the
centres are held to the same share.

**A held cell's rows keep twice what they hold.** After the same crossing the placer's rows, the room of every list
of each, held 59.3 MB for 31.4 MB of content over 496 rows at a reach of ten, and 103.8 MB for 69.3 MB over 3,182 at
thirty: within the half the reader's models are trimmed to (`PreparedModel::trimSlack`), which would give nothing back
here.

**Letting a cell go costs nothing the profile shows.** Over nineteen crossings at a reach of thirty no function of
the placer's drops reaches it; the rows' moves, before a row was held where it was made, were 0.47% of the process,
and `ChainKeys::retire` 0.06%. `check --views=island-crossing --distant-cells=30` reports `rooms-held` with no table
grown past its room.

**Not measured**: a tour's rows, each of which meets more cells than a crossing's; the handheld.
