# The device's memory as the system counts it — 2026-11-18

How two unified-memory machines' systems count what the device holds for the process, read over whole Repack tours
(`./omw release remote <host> tour`): the Windows machine's AMD integrated GPU, and the handheld under RADV, whose
content heap is its second, 6144 MiB of the system's memory the driver maps for the device (GTT). "Held" is what the
process holds of a heap in blocks, "budget" what the renderer holds content to there.

## The Windows machine's memory past its heaps

At each of the Windows machine's Repack stops at `87b6f3a4d8`, the private regions past the process's heaps held
what the device's two heaps held plus 147 to 211 MiB, from 2.3 GiB at the first stop to 8.9 GiB at the last: its
integrated GPU's memory is the process's own. The machine has 27.8 GiB.

**What its meter called swapped is not paging alone.** Windows' figure is the private memory committed and not in the
working set, which counts the GPU's pages, what the system trimmed onto its standby list and what the page file holds
alike. The whole Repack flown at `2c8d2ede85` with the device held under 4 GiB:

| flight | device held, peak MiB | process peak MiB | of it not resident | heaps' regions at the end | legs' p99 median, all / land / rooms, ms |
|---|---|---|---|---|---|
| `87b6f3a4d8` | 8542 | 20048 | 7190 | 10.8 GiB | 38.9 / 101.0 / 34.3 |
| `2c8d2ede85`, under 4 GiB | 3876 | 15881 | 13251 | 11.3 GiB | 37.8 / 87.4 / 33.7 |

With less than half the device's memory the process held 13 GiB not resident against 7, and ran as fast: the frames do
not follow the figure.

## Windows' heap summary walks the heap

The caches' budget once read the Windows heap's free memory through `HeapSummary`, which walks the process heap under
its lock. On the PBR stack at `942563a569` the game stalled 1.16 s about once a second with no zone of the frame
holding the time, the legs' p99 median 1206 ms, and the Repack at `9f41093017` reached stop 41 in four hours. At
`87b6f3a4d8`, which reads nothing of the Windows heap, the PBR stack's p99 median is 28.6 ms.

## What the handheld's driver holds for the process

The whole Repack flown at `d5ea79cc75`, the kernel's DRM accounting read at each stop's end (`drm-total-` and
`drm-resident-` of every DRM client in the process's `fdinfo`). That commit summed each client once per open file, and
the handheld's Vulkan device is two files of one client, so its figures are halved here; the client's id now counts it
once. MiB:

| stop | held / budget | VRAM objects | of them resident in VRAM | GTT objects | resident in GTT |
|---|---|---|---|---|---|
| 1 | 2280 / 6144 | 2282 | 810 | 151 | 1623 |
| 25 | 5838 / 6144 | 5847 | 817 | 153 | 5183 |
| 55, the last land leg | 5838 / 5626 | 5847 | 817 | 155 | 5185 |
| 100 | 5928 / 5416 | 5937 | 817 | 159 | 5279 |
| 154 | 5928 / 5416 | 5937 | 817 | 159 | 5279 |

- **Every block the device holds is a VRAM object**, and all but the 817 MiB the carve-out takes stand in GTT, from
  the first stop on. Read at a stop's end the placement never moves: no stop shows the driver moving objects between
  the two.
