# A room's hand-over after the land

2026-12-01. Residency walks every row a scene ever took, resting and freed among them, on every hand-over. Asked:
after the land filled the tables, what does a room pay for it?

**Measured**: `omw profile --views=census-office-wall`, and the same room as the second stop of
`--views=island-crossing,census-office-wall`, the release build on the desk, 1,200 frames each. The room stands 850
instances either way, in 2,665 slots alone and in 87,922 after the crossing.

| the room's frame, ms | median | mean | p95 | p99 | worst |
|---|---|---|---|---|---|
| place, alone | 0.16 | 0.17 | 0.23 | 0.28 | 0.69 |
| place, after the land | 0.23 | 0.24 | 0.36 | 0.48 | 0.96 |
| frame, alone | 4.14 | 4.26 | 5.12 | 5.68 | 6.49 |
| frame, after the land | 4.12 | 4.20 | 4.97 | 5.44 | 6.46 |

**Seven hundredths of a millisecond a frame at the median, two tenths at the 99th**, and nothing of it in the
frame's own time. `Residency::handOver` was 0.50% of the process's samples in the room alone, of the frame's 6.03%.

**The geometry does not recede.** In the room after the crossing the device holds 127.1 MiB of geometry for 3.41 M
vertices reached, the runs' end at some forty bytes a vertex, and nothing past it: the land rests held for the way
back out. **A view scene's texture array** is 16 MiB a doll on Mesa's AMD driver; one stands in play, the
inventory's, and a second while a character is made.

**Not measured**: the handheld, whose cores are a third as fast; the Repack's land, which leaves more rows.
