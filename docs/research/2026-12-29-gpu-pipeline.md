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

## The fog's two ray passes as dispatches

Both were ray generation launches whose only rays are ray queries. A launch's query stack is 76 entries in scratch
memory on RADV, 10240 bytes a wave, and a compute stage's 16 entries in shared memory, 2048 bytes a workgroup. The
passes' answers are the same bit for bit.

| `air` | ship | dawn | guild |
|---|---|---|---|
| handheld, launch → 8×4×1 | 8.48 → 5.81 ms, −31% | 13.16 → 8.79, −33% | |
| handheld, 8×4×1 → 4×4×2 | −3.2% | −3.9% | |
| desk, launch → 4×4×2 | 0.276 → 0.243, −12% | 0.360 → 0.314, −13% | 0.173 → 0.148, −14% |
| AMD iGPU, launch → 4×4×2 | 4.29 → 4.44, +4% | 5.09 → 5.12, +0.5% | 0.95 → 1.09, +14% |

- **A block of the scatter pass is 4×4 columns by two slices.** Against 8×4×1 and 4×2×4 it is the fastest on the desk
  and the AMD iGPU, and level with 4×2×4 on the handheld.
- **The AMD iGPU's frame does not move past its noise**, 0.3% in the guild and less outdoors, for 3.3 to 4.6% of the
  handheld's.
- **It repeats under load**: five pairs of `./omw repeat` beside another process on the desk's card agreed frame for
  frame, which a compute dispatch's queries once did not (`RtxSourceTreeTest.noComputeShaderTracesARay`).
- **The sprites' composite as a dispatch gains nothing**: `puffs` +1.2 and +2.8% on the handheld, its frame unmoved. It
  stays a launch.

## A candidate's type is not asked

Every geometry of a structure is triangles, so a ray query's candidate is one, and the three loops over candidates asked
each all the same. Without the question:

| | ship | dawn | guild |
|---|---|---|---|
| desk, `direct` | −3.5% | −5.5% | −3.9% |
| desk, `panes` | −13.8% | −16.5% | 0 |
| handheld, `bounce` | −1.5% | −1.4% | |
| handheld, frame | −0.2% | −0.2% | |
| AMD iGPU, frame | 0 | 0 | |

- **NVIDIA's compiler steps `panes` to 168 registers in two tuples**, with a sea and no maps and with a relief and no
  sea, where it held 128. It runs shorter there or level: −12.7% at the ship and 0 at Dubdilla's crystal on vanilla,
  −1.2% at the crystal and −0.7% in the guild on the PBR content. The content with maps gains nothing in `direct`.
- **Refused: `SkipAABBs` on every query**, +0.5 and +0.4% of the handheld's frame, nothing on the desk, and 0.6 to 1.0%
  off the AMD iGPU's, about its noise; and that with every flag no query asks masked out for the compiler to see, +0.3%
  of the handheld's.

## The sea's transform over its band alone

The spectrum ends at a wave of 32 units (`sShortestWave`), so of the wide tile's 512 rows 257 hold a wave and of the
narrow tile's 128, 95. The transform ran over all of them. Now the rows outside the band are neither formed, stored nor
read, the first stage's butterfly is done as the points are loaded, the last two as they are stored, and the ones
between go two a pass through shared memory: four trips where there were ten on the wide tile. Every sum is the radix-2
transform's own, rounded where it rounded, and the tiles are the same bit for bit.

| `waves` | before | after |
|---|---|---|
| handheld, ship | 1.484 ms | 0.769, −48% |
| handheld, dawn | 1.475 | 0.770, −48% |
| AMD iGPU, ship and dawn | 1.468, 1.466 | 0.711, 0.711, −52% |
| desk, ship | 0.076 | 0.052, −32% |

The rows' field falls from 6.7 MB to 3.4 MB, written once and read once a frame.

## Tried and refused

- **The instance's row split in two**, the 16 bytes a candidate reads apart from the 168 a hit does: nothing on either
  card, −0.1 and −0.2% of the handheld's frame and `trace` +4% on the desk.
- **The wavelet's and the shadow filters' taps as loops the driver keeps**: half the code and a tier fewer registers on
  RADV, and the handheld's `filter0` unmoved, `filter1` and `filter2` +2.7% and `shadow` +11.6%. The registers did not
  set their waves.
- **The wavelet's first level's tile with its normals packed**: ten waves on RADV for eight, and `filter0` +10.6% on the
  handheld, +1.5 and +4.9% on the desk: a normal is unpacked at each of 25 taps.
- **The fog's scatter pass in 64-lane blocks**, 4×4×4, pinned to 32 lanes or left to the driver: `air` +2.9% on the
  handheld at dawn and +11% on the AMD iGPU in the guild.
