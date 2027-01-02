# The ring's one cell a frame, at a reach of thirty cells

2026-12-01. `check --views=island-crossing --distant-cells=30` failed `ground-stands`: 2,746 or 2,747 cells of ground
stood at the crossing's end against 2,949 in the reach, where at the default reach of ten 357 of 357 stand. Asked:
what keeps two hundred cells from standing, a table, the reader, or the ring's rule?

**Measured**: the debug build on the desk, the ring's counts logged every twentieth frame of the crossing, 600 frames
at 12,000 units a second and a step of a sixtieth of a second, 200 units a frame.

| frame of the crossing | band's cells | held of them | lacking | ground standing | in the reach |
|---|---|---|---|---|---|
| before it moves | 3,129 | 3,129 | 0 | 2,939 | 2,939 |
| 0 | 3,149 | 3,130 | 19 | 2,951 | 2,951 |
| 300 | 3,148 | 2,983 | 165 | 2,884 | 2,947 |
| 600 | 3,144 | 2,834 | 310 | 2,750 | 2,956 |

**The ring adopted a cell on 586 of the 600 frames**, 0.98 a frame: the reader had one ready on nearly every frame,
so it is not the reader, and `rooms-held` reported no table past its room. **The band gained 1.46 cells a frame**,
the 291 it fell behind and the 586 it adopted over 600 frames. A band of reach `r` cells is a disc `r + 1` cells in
radius, which gains `2 (r + 1)` cells for each cell flown: 62 at thirty, times 200 units a frame over a cell of
8,192, is 1.51 a frame. One cell a frame is the ring's rule (`CellStreamer::adoptRead`), so the band falls behind by
the half cell a frame it gains past one, at its far rim, the reads being nearest first.

**The rule keeps up to `8192 f / (2 (r + 1))` units a second** at `f` frames a second: 7,930 at a reach of thirty
and sixty frames, 3,965 at thirty frames, and 22,300 at the default reach of ten and sixty frames, which is why the
crossing's 12,000 stands whole there.

**Not measured**: the handheld, where a frame is longer and the reader slower; a flight at the bound itself.
