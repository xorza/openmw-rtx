# Four savings in the traced frame's GPU time — 2026-12-29

A pass over the frame's GPU zones on three cards: the high-end NVIDIA laptop GPU ("desk"), the AMD handheld under RADV,
its clock held, and the low-end AMD integrated GPU under AMD's Windows driver.

## Method

`./omw release bench --window=false`, the sides turn about in one session: the desk at 1920x1080, three rounds after a
warm-up; the handheld at 1280x800, two rounds of 150 frames; the AMD iGPU at 1280x720, two rounds of 200. Medians, and
each figure below is a median's change. `seyda-neen-ship` (ship), `seyda-neen-ship-dawn` (dawn) and
`balmora-mages-guild` (guild).

**The AMD iGPU runs in one of two clock states**, which `upscale` tells apart: 2.2 ms of it in the one and 3.2 in the
other, with every zone of the trace half as long again. A run is held against one in its own state. That host had no
display attached, so its bench ran on a spike that makes no swapchain.

## A top level that allows no update, on RADV

RADV updates no top level. Asked for an update it builds whole, and a structure built to allow one holds none of the
half-size box nodes its builder otherwise makes: `radv_acceleration_structure.c` sets `RADV_BUILD_FLAG_USE_BOX16` only
without `ALLOW_UPDATE`. So every ray read full-size nodes for an update that never came.

| zone, handheld | ship | dawn |
|---|---|---|
| frame | 83.98 → 82.44 ms, −1.8% | 98.52 → 96.12, −2.4% |
| `bounce` | −4.6% | −5.6% |
| `landing` | −2.7% | −2.9% |
| `air` | −2.9% | −5.3% |
| `tlas` | −3.7% | −3.5% |

**AMD's Windows driver does update**, 1.17 ms against 5.65 for a build, and the same flag cost its frame 7.6 and 9.6%.
NVIDIA's updates in 0.03 ms against 0.20 (`2026-11-14-top-level-update-against-build.md`). So it is the driver's to say
(`DriverProfile::mUpdatesTopLevel`).

**The picture moves by one pixel.** Of nine views on the handheld eight are the same bit for bit; in the guild one pixel
of the frame moves by one step of 255, out of a few of direct light, the same ones on every run, where base agrees with
itself. A ray that meets two surfaces at one distance keeps the one its tree hands it first, which would do this; that
these pixels hold such a pair was not shown. The change moves no other driver's tree.
