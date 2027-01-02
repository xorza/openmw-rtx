# Performance

How the ray tracer's frame is measured, what the drivers do with it, what is still open, and what was tried and refused.
The figures are in the dated notes of `.notes/research/`, a kept change's own numbers in its commit, and what was
decided of the shaders in `docs/light.md`.

## Hosts and method

- **Desk** (a high-end NVIDIA laptop GPU): `./omw release bench --window=false` at 1920x1080, three legs a side in turn
  after a warm-up leg a side, each run ending the turn. A/A: frame within 1%, a zone within 1–2%, p99 within 15%. Its
  host rows move 10–20% between identical runs, so a host change is judged on the other two.
- **Handheld** (AMD, RADV, its clock held): built in the release container, run by `./omw release remote` at 1280x800,
  300 frames, legs turn about in one session. A/A: frame within 0.1% and a zone within 0.2% inside a session, a zone
  within 0.7% across two; p99 within 2%.
- **AMD iGPU** (a low-end integrated GPU, AMD's Windows driver): the harness alone, run by `./omw release remote`,
  `bench --size=1280x720 --window=false --frames=200`, two rounds. A/A: frame within 0.3–0.8%; a build beside a run
  moves it by half. Each desk tree has a clone of its own there, so an A/B of two trees builds neither again. A run
  needs the logged-on session: over SSH it compiles its pipelines and logs their registers but makes no swapchain
  (`.notes/research/2026-11-01-windows-tests-over-ssh.md`). It runs in one of two clock states, `upscale` at 2.2 ms or
  at 3.2 with the trace half as long again: a run is held against one in its own state
  (`.notes/research/2026-12-29-gpu-pipeline.md`).
- **Every host is GPU-bound.** A tour's worst frames are the host's all the same, the game's update and the interface at
  a land leg.
- **One binary a host, a shader set a side**: `--shader-source` reads a folder's modules, which compile to the shipped
  ones' code on every driver, so a shader candidate is a folder and no build, and each host reads a desk-built set.
- **RADV on the desk**: Mesa's `amdgpu` drm-shim (`../mesa/build-shim/`, built with `-Dtools=drm-shim
  -Dvulkan-drivers=amd`), `AMDGPU_GPU_ID` naming the handheld's chip: `bench --frames=1 --pipeline-code` compiles every
  pipeline for that card in seconds, and the kernel ceilings' test runs under it. `./omw kernels --liveness=<dir>` over
  that folder gives each kernel's peak and what rides each loop untouched, off ACO's IR.
- **What a kernel holds** is the driver's own answer, a pipeline a line in a run's log; its code is
  `--pipeline-code=<dir>`. The census (`shot`, `--pipeline-code`) runs the modules that count, which hold up to 17
  registers more than the shipped ones `bench` runs.
- **A patched Mesa beside the stock one** shares its cache UUID where both are one commit: a run under it starts with
  `MESA_SHADER_CACHE_DISABLE=true` and the set's pipeline cache folder removed, or it is handed the stock driver's
  kernels.
- **What a zone reads of the card's memory** is RADV's own counter, `bench --counters` (`VRAM read size`), at the
  profiling clock: its bytes are the frame's and its times are not. A zone a frame opens more than once reads one run of
  it, not the frame's sum.
- **A vanilla leg on the AMD iGPU names a profile made for it** (`--replace=config --config=<folder>`), as its own names
  the PBR stack; a vanilla tour names both expansions (`--content=Tribunal.esm --content=Bloodmoon.esm`), as the profile
  names Morrowind alone.
- **One build at a time**: a harness built from nothing peaks at about 17 GiB of memory.

## What the drivers do

- **RADV caps a kernel's waves by its shared memory as by its registers**: a workgroup's bytes rounded up to 1024, and
  65536 over that many workgroups a compute unit — 11264 bytes run 6 waves a SIMD, 9216 and 8192 run 8, 7168 and 6144
  run 10, 5120 run 12, 4096 run 16 — and the registers the driver reports are then that wave count's budget. A stage's
  ray query stack is 2048 bytes and caps nothing (`.notes/research/2026-11-15-radv-wave-tiers.md`).
- **What RADV gives a wave is a register or two past its demand, and not the demand's tier**: a stage within three of a
  tier's edge is on it.
- **RADV rebuilds the top level whole** every frame something moves, and its update costs its build; one built for a
  fast build traces no slower there. One that allows an update holds no half-size node, so none allows it there.
- **RADV stacks a launch's ray queries in scratch memory and a dispatch's in shared memory**: the fog's rays ran a third
  shorter as dispatches (`.notes/research/2026-12-29-gpu-pipeline.md`).
- **RADV carries a ray query's two intersection records from one traversal into the next**, twelve registers through
  every loop a traversal stands in; no module can say them dead (`.notes/research/2026-12-03-radv-ray-query-fields.md`).
- **AMD's Windows driver steps a kernel between register tiers** (96, 112, 128, then 141–145, 177, 190–193, 256): a peak
  past about 126 goes to 145. The trace's stages run 32-lane waves, the denoiser and the upscaler 64. It unrolls a
  stage's rays whatever `[[dont_unroll]]` asks, and holds no scratch, so registers and shared memory are what there is
  to lower (`.notes/research/2026-11-13-amd-integrated-register-tiers.md`).
- **AMD's Windows driver moves a tier for the order a resolve reads in**, the colours ahead of the rows read past the
  stack, where RADV's demand moves by one or two (`.notes/research/2026-12-03-resolve-order-registers.md`).
- **NVIDIA's compiler trades registers for shared memory**: 96 registers with 4 kB shared ran 11–18% longer than 128
  with 384 bytes. An NVIDIA kernel is judged by its time, and a regression its compiler chooses by the frame: no shape
  of a stage keeps both drivers at their best (`.notes/research/2026-11-14-nvidia-register-spills.md`).
- **A stage's registers peak in `resolve`, the ground stack's loop and the gather**, not at its rays; what rides the
  stack's loop untouched sets the tier (`.notes/research/2026-11-15-mod-maps-registers.md`).
- **The handheld's memory traffic outdoors is two thirds the landing's, the bounce's and the air's rays**; a load a
  pixel taken out of a stage is worth its bytes at 60 MB a millisecond
  (`.notes/research/2026-12-03-frame-memory-traffic.md`).
- **A tuple with maps costs the bounce on both cards, whatever the pixels wear**: vanilla under the whole tuple's
  kernels ran its bounce 26–42% longer.

## Open

| idea | evidence | state |
|---|---|---|
| The direct stage's second lamp ray | `direct` +48% in the guild on the AMD iGPU since the lamps' two strata (`1d7d4140ec`) | not read off the driver's code yet |
| RADV's landing with a relief, one register from ten waves | its peaks stand in the ground stack's loop and the laid maps' point | not found |
| `direct` with no sea on AMD's Windows driver | 126 registers where the tuple with a sea holds 112, in the guild's largest zone | not tried: nothing reads that driver's code |
| The air's froxel rays shared between frames | they read as much memory as the bounce at dawn | a look's decision, not tried |
| A resolve's own registers with a relief | the PBR stack's `direct` and `bounce` are given 10 past their demand | not tried |
| The water stage's scalar spills; the sprites' composite's four spilled registers | 65–70 spilled SGPRs in every water tuple on RADV | not tried |
| A coarser alpha level for the indirect rays' cutout tests | every cutout opaque bounds it at 6–7% of the handheld's frame; cutouts solid for the landing alone moved most pictures | not tried |
| 64-lane trace workgroups | a Turing or Ampere SM's 16-block cap binds the kernels under 128 registers | needs such a card |
| The à-trous edge stop states its departure, or matches SVGF | — | an `./omw release noise --ab` suite decides |
| NVIDIA's checkpoints on by default | — | their cost on a bench |
| The cell ring adopts by a budget | — | only if a cell's arrival measures a worst frame |
| A staging ring, with DeviceScene recording across submits in its builds | — | for a host peak and a submit length no run has measured yet |

## Refused

Each measured unless it says otherwise; not to be tried again without a new reason. What a batch does once an item and
costs next to nothing is in `.notes/research/2026-12-06-work-a-batch-does-once.md`.

- **Distant statics merged into one bottom level a cell**: faster on the handheld and slower on the AMD iGPU, and the
  pictures move, since a merged hit rounds otherwise.
- **Landings sorted by where they hit**: the handheld's landing −4.5 to −6.7%, the desk's +9–10% outdoors.
- **The landing resolved once off whichever images hold its hit**: NVIDIA 14–18% slower on the mapped contents.
- **The layers' frame made again past the stack in every tuple with maps**: the Repack's bounce +6.6–9.5% on AMD; kept
  only where the scene has a relief.
- **Stores ahead of a traversal that gain no wave**: the eye's hit ahead of its resolve, the eye's ray start made again
  past it, the placement's row read again past the stack, the material's fields grouped by where a hit reads them, a
  relief site's axes made again at the lights, a shadow ray held as a narrow record
  (`.notes/research/2026-11-09-passage-record.md`).
- **The direct stage handing the bounce its surface**, **the ambient ray as a fourth turn of the direct stage**, a
  surface kept apart for later rays, and every ray of a pixel in one dispatch: each costs the direct stage more than the
  bounce gains, or a landing slot a ray.
- **The fog's history read ahead of its rays** and the moon's turn skipped with no moons: the read past the rays is the
  desk's and the AMD iGPU's whole gain.
- **Smaller shared tiles in the clamp by decoding the short history's taps a pixel**: more waves on RADV and the clamp
  +7–13%; **the clamp's means as two reads a tap**: +2.2–2.9%; **its tile with each surface as its channel packs it**
  (`lds1`): 8 waves on RADV for 6, the handheld flat to +2.5% and the desk +2.1 to +8.0%.
- **The water's stage tracing the peel again**: the handheld's water half as long again.
- **The pane filter over the layers' tiles alone**: at most 0.3 ms on the handheld, and any faded actor is a layer.
- **A top level built for a fast build**: RADV builds it the same either way.
- **RADV's wave64 for the ray tracing launches** (`RADV_PERFTEST=rtwave64`): the handheld's dawn air a quarter longer.
- **The wavelet's and the shadow filters' taps as loops the driver keeps**: the handheld's `shadow` +11.6%, its
  wavelet level to +2.7% (`.notes/research/2026-12-29-gpu-pipeline.md`).
- **The wavelet's first level's tile with its normals packed**: ten waves on RADV for eight, and the level +10.6% on the
  handheld, to +4.9% on the desk.
- **The instance's row split in two**, what a candidate reads apart from what a hit does: no card moved.
- **A ray query's candidate read without asking its type**: the desk's `direct` to −5.5% and the handheld's frame −0.2%,
  the AMD iGPU's guild +0.5% (`.notes/research/2026-12-29-gpu-pipeline.md`).
- **`SkipAABBs` on every ray query**: the handheld's frame +0.5%, the desk level, the AMD iGPU 0.6–1.0% shorter, about
  its noise.
- **The sprites' composite as a compute dispatch**: `puffs` +1 to +3% on the handheld.
- **The fog's scatter pass in 64-lane blocks**, pinned to 32 lanes or left to the driver: 3% longer on the handheld and
  11% on the AMD iGPU than a block of 32.
- **A fence per acquire slot in the presenter**: the wait moved into `vkQueuePresentKHR`.
- **One moon ray a froxel where the sun is down**: the moons fall under `FOG_SHAFT_FLOOR` at dawn already.
- **Scene instances made by the cell preloader**: 3 ms off a crossing's worst frame for 650 MiB
  (`.notes/research/2026-11-09-instance-preloading.md`).
- **Capping the shadow ray's nearest search where the penumbra saturates** (analysis): an open ray then walks two
  traversals, and open sky rays are most of them at noon.
- **The peel's queue in workgroup shared memory**: fewer registers in `panes` on RADV, but the shared memory caps its
  waves, and the eye's stage falls from eight or nine to five
  (`.notes/research/2026-11-30-stage-records-and-stores.md`). **Its last slot cleared as a turn takes its nearest**: the
  compiler held it constant already.
- **The fog's reprojection coordinate made past its rays**, **`media`'s eye ask made again past its column**: no
  register fewer on RADV.
- **One texture point a ground stack**: a layer's own transform is the row's, held by two tests, and no zone moved.
  **Its own sheet's point made again past its layers**: no kernel fewer
  (`.notes/research/2026-12-03-resolve-order-registers.md`).
- **The sprites' emitters as a compute dispatch, a texture's mean a fact of its arrival** (analysis): sixty-four fetches
  of a coarsest level against a new field of every texture's record.
- **The fog's small fetches spared** (analysis): the texture cache serves them.
- **The eye's own solid's surface channel left to the direct stage**, a store and a load a pixel fewer: `direct` goes up
  a register tier on RADV on vanilla (`.notes/research/2026-12-03-frame-memory-traffic.md`).
- **Declined untried**: `FFX_HALF` in the upscaler (moved a still picture, `fsrcallbacks.glsl`); `fsr accumulate` under
  112 registers (AMD's own code, kept as it came); the wavelet's divisions as reciprocals (it rounds otherwise); sorting
  `SceneDesc::orderLights` (the order is the one the frame needs, `.notes/research/2026-10-22-light-ordering-share.md`);
  `[[dont_unroll]]` on the clamp's square (the shared memory sets its waves).

## For Mesa

- **RADV's ray query records are Mesa's to say dead, and the handheld runs its stock driver**: sixteen lines in
  `lower_rq_initialize` free the registers, a proposal for Mesa's tracker
  (`.notes/research/2026-12-03-radv-ray-query-fields.md`, which holds the diff). Refused: a patched driver on the
  handheld, a build nobody plays under; a second query or `rayQueryTerminateEXT` in the modules, neither of which writes
  the records.

## Cold navigation builds

The release build at `afed462d8a` on a high-end laptop, vanilla plus both expansions. `nav --build --cpus=all`
started with an empty store and took 31.62 s on 31 workers. One ground in 400 gave 374 grounds and 468 meshes.
On that sample, `perf` put 27% in opening ground, 22% in rasterization, 11% in height detail plus 3% in triangulation,
9% in erosion and 7% in regions.

### Experiments

A/A on one performance core, four runs a side, was 248.19 and 248.15 ms in voxels and 578.75 and 576.55 ms in
polygons. These are medians for the whole sample. In the table each trial follows the last one kept.

| Trial | Stage | Before → after, ms | Result |
|---|---|---|---|
| Carry two cut edges | Voxels | 250 → 221 | Keep |
| First span in the column | Voxels | 215 → 204 | Keep |
| Join both ends of an edge at once | Polygons | 598 → 601 | Drop. Looking for every match cost the gain |
| Test eight columns together | Polygons | 590 → 540 | Keep |
| Reduce the largest step with packed minima and maxima | Polygons | 540 → 516 | Keep |
| Infer neighbours where all the floors survived | Polygons | 522 → 459 | Keep |
| Merge water into columns in order | Polygons | 458 → 435 | Keep |
| Start and finish erosion in the distance passes | Polygons | 437 → 408 | Keep |
| Take the radius when opening the ground | Polygons | 410 → 407 | Keep |
| Height samples in groups of four or eight in C++ | Polygons | 407 → 422, 409 → 432 | Drop. Both loops stayed scalar |
| Four samples in SSE | Polygons | 408 → 383 | Keep |
| Index edges by their ends | Polygons | 394 → 383 | Try a smaller table |
| Direct outlines of complete layers | Polygons | 376 → 335 | Keep |

The first combined trial through the four samples took 21.99 s for the world and gave the same digest as the start.

The Fullrest Repack took 151.35 s. A single room, Deep Waters, took 128.33 s. A probe with the first round of
changes took 125.00 s, of which that place took 105.40 s, all but 6 ms of it in building tiles. On that room
alone, `perf` put 44% in opening ground and 40% in regions. Long stacks of floors meant starting each search from
the bottom and testing every pair of floors for overlap at every column. The sample below is 15 of its 152
grounds, chosen with `--every=17`, for 45 meshes. A single run of the whole sample on one core.

| Trial | Vanilla, ms | Deep Waters, ms | Result |
|---|---|---|---|
| Triangular table of edges, half the space | 335 → 332 | | Keep |
| Another check for merging a single span, and round up with ceil | 203 → 207 | | Drop the check |
| Round up with ceil | 204 → 199 | | Keep |
| Mark columns occupied by the current layer | 335 → 332 | 4,809 → 2,755 | Keep |
| Advance up neighbouring columns with the floor | 329 → 323 | 2,755 → 893 | Keep |
| Scan the sides in order and look up a column only at the start of an outline | 323 → 316 | | Keep |
| Carry height bounds from one cut to the next | 196 → 196 | | Drop |
| Fill rows of flat triangles at one height | 197 → 187 | | Keep |

Through flat triangles the whole build took 19.12 s for vanilla and 106.35 s for Fullrest. The longest room
in Fullrest fell from 128.33 s to 32.16 s.

The last trials used the vanilla sample, with a second sample of one ground in 1,400 of Fullrest
(403 grounds, 661 meshes) where named. Times in ms for the whole sample.

| Trial | Vanilla | Fullrest | Result |
|---|---|---|---|
| Join rows as soon as the next is open | 319.77 → 316.60 | | Keep. Deep Waters 865 → 857 |
| Reuse the ceilings for distances | 316.60 → 315.35 | | Keep. Deep Waters 857 → 852 |
| Start the distance pass a row behind the joins | 312.67 → 311.97 | | Drop. Within noise |
| Check for a flat patch before sampling | 313.53 → 311.62 | | Drop. Crowd 1.75 → 1.95 |
| Read complete layers in place | 317.14 → 314.35 | | Keep. Saves a copy and an allocation |
| One pool for all spans, voxels | 187.10 → 183.80 | 378.60 → 375.20 | Keep |
| Four columns together | 310.45 → 314.53 | 539.16 → 549.62 | Drop |
| Sixteen columns together | 313.17 → 313.78 | 542.94 → 545.13 | Drop |
| Round four heights together, voxels | 184.37 → 212.07 | 376.85 → 423.35 | Drop |
| Scan for empty ground before cutting regions | 311.28 → 312.18 | 540.58 → 539.39 | Drop. Within noise |

### Decisions

- **Eight columns in ordinary C++.** The compiler emits packed unsigned minima and maxima. On irregular ground
  the same ledge and join tests walk each stack in order. Keeping a cursor took Deep Waters from 2,755 to 893 ms.
- **Four height samples in SSE.** The two scalar loops cost time. Explicit lanes saved 25 ms on the vanilla
  sample and need only the project's existing instruction set. The triangular edge index takes 16 KiB per worker.
- **Keep the tile format and key.** The cold builds produced the same tiles. The comparisons and counters are in
  [the measurements](research/2027-01-01-cold-navigation-builds.md).

The incremental release benchmark build peaked at 556 MiB in its memory scope. The largest child reported
559 MiB of resident memory.

### Another pass at the cold build

At `4da8757e94`, sampling the whole preparation with `perf` put 28% of vanilla and 30% of Fullrest in
rasterization. The calls for objects alone took 16% and 22%. Opening the ground took 26% and 28%, including
13% and 14% in finding the floors. Gathering and ordering the geometry took 5% and 7%. An A/A over the same
vanilla grounds as above, two runs a side and back in reverse order, differed by 0.04% in voxels and 0.36%
in polygons.

The first trials target steps repeated for every floor, triangle cut or corner. A single span has no ceiling
to test. Most cuts fit the field's height. Ordering the corners with their indices could spare a search for
each one afterwards.

| Trial | Vanilla, ms | Fullrest, ms | Result |
|---|---|---|---|
| Skip the ceiling test on the top span | 314.13 → 320.68 | 546.62 → 561.20 | Drop |
| Limit the steps once per ledge | 312.75 → 310.05 | 542.19 → 534.68 | Keep |
| Copy the grid shape into the rasterizer | 184.52 → 184.81 | 375.59 → 376.39 | Drop |
| Carry the next ceiling in the ledge test | 306.54 → 304.83 | 528.33 → 529.84 | Drop |
| Clamp heights before conversion | 183.46 → 184.08 | 374.21 → 377.32 | Drop |
| Clip heights only outside the field | 183.04 → 181.41 | 374.75 → 371.60 | Keep |
| Skip neighbours below the lowest floor or ceiling | 305.90 → 299.05 | 528.75 → 516.97 | Keep |

Gathering the town's 81 tiles took 10.19 ms. Carrying the original index with each sorted corner brought it
to 6.67, an integer sort key for the first two coordinates to 5.46 and a cache of 256 shared corners to 3.58.
Replaying the triangles from the samples, land in rows and objects shuffled, gave the following medians.
Each replay checked the vertices, indices, areas and land count against the captured geometry.

| Ordering the ground | Vanilla, ms | Fullrest, ms |
|---|---|---|
| Original | 33.84 | 96.38 |
| Carry indices | 20.16 | 58.34 |
| Pack two coordinates | 16.13 | 49.13 |
| Cache 64, 256, 1,024 or 4,096 corners | 12.03, 10.39, 9.71, 9.27 | 40.57, 35.69, 31.96, 29.72 |
| Link the occurrences instead of a second scan, 256 slots | 10.41 | 35.62 |
| Sort indexed triangles, 4,096 slots | 6.74 | 28.40 |
| Hand-written order on triangle indices | 6.87 | 28.76 |
| Pack area with first index | 6.72 | 28.16 |
| Reuse 16,384 slots, packed or plain coordinates | 6.65, 6.88 | 24.12, 23.98 |
| Three probes per lookup | 8.74 | 27.03 |
| 32,768, 65,536 or 262,144 slots | 6.86, 6.84, 6.85 | 22.73, 21.61, 21.55 |
| Tuple order, 65,536 slots | 7.21 | 23.20 |
| 16-bit slots | 6.83 | 21.58 |
| Grow with the input up to 65,536 slots | 6.97 | 21.62 |

**Sort the indexed triangles.** A sorted vertex number gives the same order as its coordinates. A direct
lookup avoids sorting most repeated corners. The exact comparison and final sort make a collision or stale
entry harmless. Keep plain coordinates and one probe. Rotating the coordinate bits before mixing took 7.00
and 24.12 ms at 16,384 slots, within 1% of multiplying by three separate constants. The worker keeps the
scratch space, up to 256 KiB for the lookup. Gathering the town took 2.69 ms, down from 10.23.

In Deep Waters, opening ground still took 51% of samples and height detail 19%. Five of the fifteen grounds
have 29 uninterrupted layers. Many other columns match all the way up to the last few floors. The next
trials test how much of the work can be shared across layers. For water, 219 of 256 flooded vanilla meshes
and 192 of 221 on Fullrest have one sheet over the whole field. These can skip the coverage tests.

| Polygon construction | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Any number of full layers | 303.02 → 306.31 | | 753.44 → 502.98 | Keep with the area check below |
| Specialize the first two layer counts | 305.22 → 302.99 | 518.60 → 516.89 | | Compare with one generic check |
| Compare areas a column apart | 303.22 → 302.67 | 518.31 → 519.59 | 505.01 → 505.41 | Keep the simpler check |
| Inline water overlay | 302.10 → 301.37 | 519.96 → 519.31 | | Drop |
| Omit coverage tests for a full sheet | 301.46 → 297.94 | 518.68 → 515.17 | | Keep |
| Merge the sheet in one forward copy | 297.44 → 290.78 | 511.73 → 509.94 | 512.68 → 500.65 | Keep |
| Check each row for the shore | 289.59 → 288.98 | 508.36 → 509.51 | | Drop |
| Share a loop across sheet counts | 289.35 → 293.52 | 509.04 → 508.59 | | Drop |
| Append neighbours into reserved space | 290.59 → 290.57 | 508.51 → 508.64 | 505.51 → 501.58 | Keep |
| Walk along neighbours to sample detail | 289.84 → 292.80 | 507.39 → 505.85 | 498.97 → 483.65 | Drop |
| Remember exits while tracing contours | 290.90 → 284.05 | 506.44 → 499.51 | 499.23 → 473.36 | Keep |
| Separate direction and exit bytes | 284.36 → 284.99 | 495.40 → 501.64 | | Drop |
| Use bit fields for the same flags | 284.01 → 287.32 | 496.67 → 506.03 | | Drop |
| Remember the previous layer for detail | 286.74 → 285.25 | 496.34 → 500.83 | 470.58 → 444.63 | Drop |
| Check the first layer before the hint | 284.45 → 284.53 | 495.20 → 500.34 | 471.80 → 442.40 | Drop |
| Skip matching lower floors in tall columns | 284.23 → 286.57 | 495.84 → 504.40 | 474.09 → 405.07 | Drop |

Moving the common lower floors into their own function, selecting the loop once per field and preventing
inlining took 287.42, 284.79 and 287.94 ms on vanilla, 505.61, 504.06 and 507.62 on Fullrest and 410.31,
411.30 and 408.66 in Deep Waters. All slowed ordinary fields. The next candidate checks the slope across
eight columns together. Among the two-layer columns still taking the general path, 780,456 on vanilla and
1,779,496 on Fullrest passed this check.

| Voxel construction | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Insert from the top | 182.49 → 181.70 | 371.86 → 376.01 | 228.22 → 103.31 | Keep with linear copy |
| Also copy single spans linearly | 182.36 → 179.36 | 372.32 → 370.24 | 229.12 → 104.19 | Keep |
| Hybrid span order | 185.67 | 388.99 | 115.77 | Drop |
| Batch row fills | 179.27 → 190.87 | 369.54 → 386.20 | | Drop |
| SSE across cuts, two layouts | 180.23 → 182.41, 177.93 → 180.19 | 380.30 → 373.71, 366.70 → 369.44 | | Drop |
| Promote the 16-bit height before comparing | 179.36 → 177.59 | 371.32 → 366.28 | 103.79 → 103.11 | Keep |
| Inline span insertion | 177.66 → 174.81 | 368.87 → 359.37 | | Keep |
| Inline pool reuse | 175.69 → 174.66 | 360.23 → 356.90 | 101.45 → 91.64 | Keep |
| Use zero for the end of a chain | 173.31 → 171.74 | 357.27 → 354.99 | 91.30 → 91.07 | Keep |

The top span is often the next one a triangle touches, especially in a stack of floors. Scanning down
reverses the order of a merge. Only the top span can raise its upper end, so merging that span last
preserves the bottom-up choice of area. The synthetic room took 0.331 ms with zero as the sentinel,
down from 0.347.

| Polygon construction | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Limit the ledge scan to one neighbour | 281.35 → 284.20 | 495.29 → 497.49 | 470.15 → 476.55 | Drop |
| Recheck the step for short gaps only | 282.17 → 282.13 | 494.59 → 497.81 | 471.47 → 470 | Drop |
| Address detail samples by row | 284.98 → 283.96 | 498.19 → 496.33 | 480.96 → 468.67 | Keep |
| Find the matching region with `std::find` | 283.15 → 285.85 | 495.35 → 499.03 | | Drop |
| Remember possible sides when gathering pieces | 282.79 → 276.60 | 494.30 → 488.46 | 462.71 → 459.76 | Keep |
| Hold the array addresses during the scan | 280.27 → 274.76 | 490.21 → 485.14 | 458.11 → 452.12 | Keep |
| Reorder the writes | 274.78 → 277.89 | 499.80 → 493.17 | 454.82 → 463.08 | Drop |
| Local column count and views | 274.81 → 278.12 | 485.11 → 492.01 | 452.73 → 462.67 | Drop |
| Use spans for the same arrays | 274.74 → 276.38 | 485.20 → 492.71 | | Drop |
| Filter aligned columns up to two layers | 274.29 → 270.53 | 484.73 → 478.89 | 456.97 → 468.53 | Extend |
| Include three layers | 271.2 → 265.5 | 477.9 → 473.2 | 465.2 → 466.0 | Extend |
| One slope check for any number of layers | 265.09 → 262.79 | 473.95 → 467.67 | 465.88 → 361.80 | Keep |

On the first whole vanilla profile here, before the row addresses, side marks and alignment changes, the
same 200,290 meshes took 17.72 s. Rasterization still took 29.4% of CPU samples, opening ground 26.3%
and detail 12.6%. Of the 551,152 columns in groups starting with six or more layers in Deep Waters,
431,744 aligned and 186,552 also had room to take any step. Checking complete layers beyond the first
two could bring those into the direct neighbour join. Rasterization still initializes a fixed array for
each part of a triangle and tests for the first corner on each addition. Long triangles also keep cutting
the same two edges across successive rows.

| Continuing aligned runs through the joins | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Check all layers before copying | 263.58 → 265.57 | 467.22 → 471.00 | 363.20 → 349.03 | Drop |
| Specialize copying one and two layers | 262.55 → 267.70 | 467.86 → 478.73 | 363.01 → 343.90 | Drop |
| Check tall stacks at the join | 263.54 → 260.86 | 466.49 → 464.11 | 365.26 → 351.66 | Keep |
| Also check two layers at the join | 262.13 → 269.63 | 462.69 → 477.73 | 352.18 → 352.34 | Drop |
| Share the loop with individual floors, 32-bit counts | 262.03 → 264.60 | 464.80 → 471.87 | 351.78 → 355.67 | Drop |
| Shared loop, byte counts, against the slope check alone | 262.63 → 263.31 | 466.13 → 472.38 | 362.76 → 352.86 | Drop |
| Share the check on each floor, 32-bit counts | 261.09 → 263.19 | 463.56 → 474.48 | 351.79 → 353.51 | Drop |
| Share just the append, 32-bit counts | 261.07 → 264.18 | 463.80 → 473.44 | 351.32 → 354.19 | Try byte counts |
| Record which sweeps meet instead of counting contacts | 268.19 → 261.65 | 474.36 → 465.04 | 354.08 → 346.37 | Keep |
| Hold the row arrays and return to byte counts | 257.83 → 256.20 | 462.70 → 455.94 | 343.77 → 342.48 | Keep |
| Test for no side separately from all sides | 256.44 → 262.30 | 462.72 → 473.90 | 341.86 → 342.87 | Drop |

A region continues only if a single sweep claims it. A second sweep can mark it as shared at the first
contact. A discontinued region never occurs on the next row, so only continued regions need clearing.

The vanilla triangles crossed 1,819,583 rows. On 1,540,090 of them the cut met the same two edges as the
last one. Fullrest had 2,546,202 such cuts in 3,260,121 rows. Also 8,943,194 of the 9,921,042 columns
crossed in Deep Waters were in long rows of triangles entirely within one voxel in height. Heights in a
column that round to the same voxel can share a fill if every intersection stays between its endpoints.

| Rasterization trials, whole voxel stage | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Leave the cut's array uninitialized | 171.83 → 172.76 | 354.71 → 355.04 | 91.00 → 92.08 | Drop |
| Use extrema instead of the first corner | 172.60 → 186.75 | 354.32 → 374.71 | 92.14 → 97.36 | Drop |
| Direct path for a single row | 171.82 → 190.18 | 355.04 → 386.11 | 91.92 → 103.96 | Drop. The compiler outlined the row |
| Same test in the row loop | 173.28 → 178.91 | 355.41 → 364.86 | 91.14 → 98.10 | Drop |
| Keep the two edges across row cuts | 171.80 → 170.11 | 358.30 → 350.80 | 91.52 → 90.22 | Keep |
| Fill a triangle in one voxel as flat | 170.04 → 167.24 | 350.81 → 346.75 | 89.94 → 65.75 | Keep |
| Also test individual rows six columns or longer | 167.63 → 167.46 | 349.14 → 349.46 | 65.73 → 65.25 | Drop |

The next whole vanilla profile took 15.635 s for the same digest. Rasterization took 30.4% of samples,
opening ground 24.7%, height detail 12.9% and regions 7.1%. In detail the flood out from region boundaries
checked four bounds for each neighbour. In finishing the solids, stores reloaded each array's address.

| Trial | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Hold the output addresses in finishing the solids, voxels | 168.10 → 167.01 | 347.97 → 344.73 | 65.63 → 64.97 | Keep |
| Spell the four neighbours out in detail | 254.96 → 256.17 | 453.58 → 458.84 | 346.60 → 339.37 | Drop |
| A filled rim round the height patch | 254.96 → 249.62 | 453.84 → 445.72 | 342.70 → 337.93 | Keep |
| Queue the patch offset instead of the column and row | 250.41 → 252.79 | 445.30 → 453.07 | 338.66 → 332.48 | Drop |
| Share the two sides of the rim across rows | 250.11 → 254.34 | 444.77 → 457.12 | 338.16 → 340.87 | Drop |
| Detect the edge by the largest neighbour, by position | 249.47 → 252.63 | 446.36 → 450.99 | 336.96 → 346.67 | Drop |
| Detect it by value | 250.00 → 252.67 | 444.89 → 452.24 | 338.76 → 338.22 | Drop |
| Floor both height limits together, voxels | 166.61 → 171.52 | 345.12 → 355.25 | 65.99 → 66.80 | Drop |
| Linearize the water scan and compare with a clamped height | 249.89 → 253.07 | 445.57 → 448.40 | | Drop |
| Keep world heights for land, voxels | 166.90 → 167.28 | 345.56 → 345.00 | | Drop |
| Same trial, polygons | 249.51 → 250.11 | 446.11 → 443.80 | | Drop |
| Check layers within the walker's border, index each column | 251.27 → 252.32 | 445.58 → 456.38 | 339.74 → 325.48 | Drop |
| Require a fixed row stride | 250.03 → 247.64 | 445.44 → 444.96 | 338.69 → 320.90 | Keep |

Of the additional fields that fit a complete layer inside the walker's own border, 9 of 10 in vanilla,
8 of 9 in Fullrest and both in Deep Waters had a constant distance in memory from one row to the next.
The outer strip is never consulted in opening the ground. No more than 19 of 468 vanilla meshes and 50 of
661 Fullrest meshes shared a height and water level with an earlier size on the same ground. They would
still differ in radius and border. Only 36,099 of the 12,940,126 open Fullrest floors went to a walker
of radius one and none in the other samples, too few to specialize erosion.

The detail triangulation cuts the same polygon again for each new sample it takes. For each directed edge
a search over a prefix of the vertices has a repeatable winner up to the first near tie. At a tie a choice
depends on which edges have already been added. Try saving only the independent results.

| Polygon construction | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Reuse the circle area and omit testing vertex identities | 247.18 → 250.37 | 443.53 → 449.95 | 320.87 → 322.00 | Drop |
| Keep a choice for each direction of an edge | 248.09 → 241.11 | 443.84 → 448.92 | 320.45 → 326.18 | Refine |
| Wait for a second candidate before finding the circle | 250.44 → 241.54 | 444.17 → 447.27 | 318.57 → 322.15 | Try one choice |
| Defer the circle alone | 247.06 → 251.85 | 443.29 → 454.99 | 318.53 → 321.52 | Drop |
| One choice, tagged by direction | 247.78 → 241.22 | 444.36 → 449.22 | 319.87 → 321.97 | Test with tall columns |
| Also try the previous layer in columns four or more deep | 247.38 → 239.87 | 443.88 → 441.23 | 320.26 → 294.22 | Keep |

For detail alone, six interleaved passes over the same meshes and open fields gave the medians below in ms.
The initial comparison replayed 5,365, 11,911 and 2,307 polygons and compared all three output arrays,
including the vertex bytes. This isolates changes of a few ms from shifts elsewhere in the polygon build.

| Detail | Vanilla | Fullrest | Deep Waters |
|---|---|---|---|
| Start, separate choices with deferred circles, one choice | 69.10, 58.01, 57.38 | 79.26, 72.66, 71.64 | 69.32, 70.68, 71.48 |
| One choice, hint from four or eight floors, always, or after the first two | 57.87, 58.32, 58.22, 57.88, 58.08 | 71.90, 72.15, 71.90, 71.54, 71.96 | 70.49, 43.23, 44.62, 48.45, 48.54 |
| Four, third vertices on the stack, skip empty SIMD masks | 58.84, 58.51, 58.66 | 72.63, 72.58, 73.34 | 44.33, 49.20, 44.41 |
| Four, broadcast slopes once, reuse old slopes, both | 58.73, 56.66, 59.44, 57.20 | 72.66, 71.55, 73.16, 71.78 | 43.73, 43.87, 44.12, 43.99 |
| Outer loop over new slopes, also broadcast | 59.00, 56.96 | 73.02, 71.38 | 43.98, 42.69 |
| Four, broadcast, index the next hull vertex, both | 58.57, 56.36, 57.63, 55.63 | 72.66, 70.86, 71.24, 69.82 | 43.72, 43.46, 43.75, 43.36 |

A slope's coordinates are broadcast into SSE lanes once per four samples. Moving that to slope construction
and indexing the hull both helped detail, but the combined polygon time went from 240.04 to 244.88 ms
in vanilla, 440.38 to 445.75 in Fullrest and 297.89 to 295.52 in Deep Waters. Profile the difference.

Sampling 23 passes put 10.23% of the vanilla benchmark in adding a polygon's detail before, 8.84% after.
Opening ground took 41.27% and 42.26%, regions 11.72% in both. In six more alternating passes the hull index
took 242.08, 447.54 and 298.19 ms against 242.49, 439.91 and 296.82 ms without it. Dropped the index.
Broadcasting just the slopes took 236.78, 438.72 and 295.75 ms against 239.31, 439.73 and 295.39 ms.
Keep the broadcasts. This uses 224 bytes a triangle for the slopes and 31.75 KiB per worker for the table of
edges and choices. Initializing that table in full on construction moved none of the three times by 0.3%.

The next whole vanilla profile took 15.37 s for the same 200,290 meshes. Rasterization took 31.6%, opening
ground 26.1%, height detail 10.5%, regions 7.1% and merging polygons 2.6%. Most pairs of pieces share
no edge. Mark a bit per undirected edge to rule pairs out cheaply. For the rest, compare against every
corner of one polygon at once. Reversing the search through the other lets it stop on the first match
while keeping the same edge for folded contours.

| Building the polygon mesh from captured outlines, 12 passes | Vanilla, ms | Fullrest, ms | Deep Waters, ms |
|---|---:|---:|---:|
| Original, reversed search | 9.06, 9.60 | 30.75, 33.70 | 0.469, 0.450 |
| Mask of 32 bits, also reverse | 7.16, 6.68 | 22.79, 21.35 | 0.470, 0.449 |
| Reverse with sums, with branchless comparisons | 9.14, 8.75 | 31.86, 30.56 | 0.447, 0.441 |
| Mask of 64 bits, SIMD alone, both | 5.77, 5.24, 4.71 | 17.41, 16.34, 13.69 | 0.447, 0.416, 0.425 |
| Both, avoid division at the end of a ring | 4.59 | 13.45 | 0.423 |
| Hash by sum, XOR, five times the lesser plus the greater, triangular index | 4.73, 5.52, 4.47, 4.58 | 13.74, 17.05, 13.20, 13.40 | 0.422, 0.416, 0.417, 0.427 |
| Third hash, native counts, test length first, also skip full pieces | 4.41, 4.47, 4.45 | 12.96, 13.15, 13.09 | 0.419, 0.415, 0.416 |

Keep the 64-bit mask with the third hash, native counts and SIMD. The complete polygon stage took
239.62 → 238.36, 438.76 → 421.67 and 299.86 → 300.15 ms. Comparing 2.4 million pairs to the nested loops
gave identical answers, including 1,086,781 with a shared edge.

The two passes of erosion look up the ends of four steps, with a conditional move before reading either
diagonal. Putting a maximum distance before the array lets the missing neighbour index wrap to that slot.
A missing diagonal can never win against a side on the boundary.

| Erosion by itself, six passes | Vanilla, ms | Fullrest, ms | Deep Waters, ms |
|---|---:|---:|---:|
| Original, padded, SIMD test of four sides, maximum of four | 29.69, 28.91, 30.37, 30.88 | 49.65, 49.34, 50.49, 52.31 | 43.49, 41.39, 44.35, 44.75 |
| Mask the output area, skip distance two, SIMD and mask, pad and mask, pad and SIMD | 30.13, 30.13, 30.51, 29.08, 29.70 | 50.39, 50.96, 50.82, 48.61, 50.21 | 44.77, 43.83, 45.80, 42.10, 42.32 |
| Padded, reverse the last minimum, local distance, bitwise test, short-circuit zero | 28.82, 28.41, 28.94, 29.03, 33.45 | 49.31, 48.15, 48.97, 49.24, 56.75 | 41.17, 41.60, 40.88, 41.69, 44.61 |

Padding alone took 232.03 → 235.17, 420.90 → 422.13 and 301.60 → 292.70 ms on whole polygons.
SIMD alone took 233.28 → 234.20, 421.24 → 424.24 and 300.84 → 297.82 ms. Keep padding with the
reversed minimum at 236.52 → 234.87, 421.49 → 421.03 and 297.69 → 292.23 ms.

Follow-up trials targeted the corner classification at a clipping line and the checks at the start of a run.
The scan of regions checked the border at every contact. A border that stays zero until the sweep finishes
naturally rules out all those contacts.

| Trial | Vanilla, ms | Fullrest, ms | Deep Waters, ms | Result |
|---|---|---|---|---|
| Add each corner once after clipping, voxels | 169.11 → 168.10 | 350.91 → 346.96 | 65.74 → 65.58 | Try branching earlier |
| Test for a strip before the first cut | 168.97 → 181.79 | 348.71 → 371.19 | 65.09 → 64.70 | Drop |
| Classify by the current side first | 168.36 → 165.94 | 348.58 → 342.46 | 65.39 → 66.10 | Simplify |
| Carry the previous two height extrema | 168.66 → 167.07 | 350.01 → 352.14 | 66.13 → 65.93 | Drop |
| Group the two same-side cases against classifying the current side first | 166.13 → 166.65 | 343.21 → 343.61 | 66.19 → 65.90 | Share the intersection |
| Far side first against the original cut | 169.22 → 167.56 | 350.31 → 345.51 | 65.83 → 67.61 | Drop |
| Near side first against the original cut | 169.42 → 167.31 | 350.22 → 343.87 | 66.31 → 67.53 | Keep for the two full samples |
| Reject by the end columns first, polygons | 233.44 → 233.49 | 422.06 → 425.40 | 292.75 → 290.40 | Drop |
| Compare adjacent column counts | 233.47 → 232.71 | 422.72 → 421.08 | 291.98 → 287.12 | Keep |
| Short-circuit on each row | 232.49 → 234.49 | 423.43 → 425.22 | 291.56 → 294.81 | Drop |
| Three separate row checks | 232.49 → 232.57 | 421.31 → 423.79 | 291.27 → 290.45 | Drop |
| Paint the border after sweeping | 231.80 → 230.66 | 422.89 → 420.15 | 290.35 → 287.86 | Keep |
| Paint each corner only once and select by area | 230.65 → 231.37 | 419.98 → 420.42 | 286.89 → 286.00 | Drop |
| Record the area for every floor of a piece | 230.57 → 231.60 | 421.97 → 419.60 | 289.75 → 286.72 | Drop |

Integer comparisons on the packed span heights also affected the generated code. The standard signed/unsigned
comparisons helped voxel insertion at 167.12 → 165.82, 344.61 → 341.38 and 65.59 → 65.37 ms. In the water
overlay six interleaved passes gave 230.94, 233.59, 230.82 ms for the initial version, the standard comparisons
and widening the stored height before comparing. Fullrest gave 419.69, 425.34, 418.64 and Deep Waters 288.32,
289.15, 288.56. Keep widening in the overlay.

The next empty vanilla build under sampling took 14.61 s, 416.58 CPU seconds. Polygon merging fell to 0.61%
of samples. Rasterization took 32.6%, opening ground 25.8%, height detail 11.0%, regions 7.1%, outlines
3.6% and finishing the solids 3.2%. In the hot instructions the two intersections still depend on the preceding
cut. The span copy already loads the link just once. Finding a layer in the height patch still cost about a
fifth of the samples charged directly to adding height detail.

| Detail alone, six interleaved passes | Vanilla, ms | Fullrest, ms | Deep Waters, ms |
|---|---:|---:|---:|
| Start | 56.53 | 71.37 | 48.16 |
| Test the lowest floor before the hint | 55.26 | 69.37 | 43.44 |
| Also record a hit on the first floor | 54.88 | 68.97 | 43.65 |
| Check single floors separately | 54.85 | 68.66 | 41.83 |
| Try the hint only when it names a high floor | 56.09 | 70.74 | 48.58 |

Checking single floors separately in the whole polygon stage lost at 230.87 → 231.95, 419.80 → 424.58,
286.67 → 292.50 ms. Checking the first floor and updating the hint took 230.37 → 228.94,
417.81 → 416.98, 285.00 → 285.03 ms. Repeat in reverse order too.

With six passes, the original, checking and updating, and checking alone took 230.71, 228.73, 229.68 ms
in vanilla, 420.87, 417.84, 421.85 in Fullrest and 283.85, 286.21, 292.20 in Deep Waters. Keep the original
search. The gains on short stacks came at the expense of the deep ones.

### Second pass against `4da8757e94`

The [whole-build results](research/2027-01-01-cold-navigation-builds.md#second-pass) include the place
times and the hardware counters. On one performance core the combined changes took 312.08 → 230.79 ms
to build the vanilla polygons, 539.57 → 420.01 for Fullrest and 833.19 → 284.50 for Deep Waters. Voxels
took 183.65 → 166.65, 376.32 → 344.50 and 228.43 → 65.08 ms. The town's 81 tiles took 10.21 → 2.70 ms
to gather. All benchmark output digests matched.

| Synthetic scene, six passes, ms | Voxels | Polygons |
|---|---:|---:|
| Crowd | 0.538 → 0.513 | 1.946 → 0.925 |
| Hills | 0.308 → 0.291 | 0.760 → 0.524 |
| Room | 0.336 → 0.336 | 0.607 → 0.456 |
| Seabed | 0.288 → 0.250 | 0.228 → 0.174 |
| Shore | 0.333 → 0.311 | 0.840 → 0.592 |

The saved work is predominantly instruction count. Across four runs with four passes of each stage,
instructions fell 28.5%, cycles 20.3% and L1 data load misses 3.7%. Total cache misses were within 0.02%.

## Navigation rasterization and storage, 2027-01-01

The next reference was `f8a156e0c7`. A 31-worker vanilla preparation under sampling took 15.295 s,
435.13 CPU seconds. Rasterizing the solid spans used 32.73% of CPU samples, opening them 25.62%,
writing a place 0.28% and LZ4 compression within it 0.23%. The compiler paired the two divisions in
a strip. The busiest instructions after the intersections were the height bounds and voxel rounding.
The same vanilla, Fullrest and Deep Waters samples as in the second pass ran on one performance core.
Each trial checked the output against the original.

### Decisions

**Keep full precision for geometry.** Round-tripping the three coordinates through binary16 changed
330 of 374 vanilla solid fields and 379 of 403 Fullrest fields. It changed 287 of 468 and 390 of 661
meshes, respectively. Rounding the horizontal coordinates alone changed 260 and 354 meshes. Rounding
heights alone changed 159 and 284. Rounding just the detail coordinates for storage changed all 452
and 610 nonempty meshes. The solid span limits and mesh corners already use 16-bit integers.

**Keep direct neighbour indices.** The 373 vanilla, 609 Fullrest and 28 Deep Waters meshes that
went through opening had up to 63,130, 110,374 and 721,718 floors. No link spanned more than 584,
1,041 and 4,582 slots, respectively. A 16-bit displacement halves the 16 bytes of links per floor,
but each use adds an operation before the next dependent load. Those numbers bound the samples
alone. The trials excluded the cost of supporting longer links on other content.

| Opening ground, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Reference | 102.17 | 229.51 | 151.51 |
| 16-bit unsigned displacements | 107.52 | 242.16 | 171.94 |
| Signed displacements | 107.15 | 242.23 | 165.94 |
| Unsigned and 16-bit clearance | 107.98 | 244.87 | 171.90 |
| Detect a missing link by minimum | 108.83 | 245.23 | 172.38 |
| Only fields of at most 65,535 solid spans | 74.98 | 105.63 | |
| Direct 16-bit links | 76.11 | 107.32 | |
| Direct 16-bit links starting at one | 74.92 | 106.05 | |
| Direct 32-bit links starting at one | 75.96 | 106.57 | |
| All fields, fresh reference | 101.21 | 233.30 | 154.64 |
| 16-bit ceilings, decode the sky | 102.32 | 233.39 | 156.70 |
| Store the highest step that fits | 102.69 | 234.23 | 154.97 |
| Also keep the space for regions | 101.49 | 232.70 | 154.39 |
| Count the sky as voxel 65,535, sample only | 103.43 | 237.21 | 153.67 |

### Building solids

The vanilla sample filled 8,192,000 empty land columns out of 9,974,628 visits. Four visits added a
separate layer. Fullrest had thirteen such visits. A single span per land column would lose them.
Objects went below existing spans 2,505,954 times and 8,429,426 times, respectively. In Deep Waters
8,496,109 of 9,859,254 visits went above the top and 8,887,476 fills were on flat rows.

| Rasterization with span assembly, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Reference | 166.33 | 342.82 | 68.26 |
| Compare 16-bit heights | 167.84 | 348.17 | 67.23 |
| Check for a contained span first | 178.89 | 365.40 | 59.93 |
| Eight-byte span, 24-bit link, sample only | 170.58 | 349.08 | 60.14 |
| Align spans to 16 bytes | 167.95 | 349.49 | 70.08 |
| Make the new span before insertion | 167.79 | 349.48 | 66.52 |
| Special case above the top | 172.02 | 356.16 | 57.44 |
| Fresh reference | 165.97 | 342.63 | 66.51 |
| Hold vertical limits | 168.76 | 348.98 | 64.89 |
| Linear column index | 168.46 | 346.72 | 64.02 |
| Also hold limits | 166.97 | 344.93 | 64.39 |
| Force insertion out of line | 171.34 | 354.28 | 64.39 |
| Force it inline | 187.88 | 380.47 | 66.41 |
| Force pool growth inline | 169.41 | 351.36 | 58.43 |

Of 1,025,852 land rows, 973,700 had four corners in vanilla. The three most common first cuts took
the final two corners, just the third, or just the fourth. Specializing the general split at those
corners cost as much in checks as it saved.

| Column clipping, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Reference | 166.08 | 341.02 | 66.35 |
| Direct split at last two | 166.05 | 342.21 | 65.07 |
| Also the single corners | 168.75 | 346.20 | 65.10 |
| Last or first pair | 166.81 | 343.97 | 66.43 |
| Both pairs and singles | 169.32 | 347.27 | 66.09 |
| Unroll by four | 167.65 | 344.60 | 65.42 |
| Specialize four corners | 166.84 | 344.63 | 64.35 |

None of these changes held up on both ordinary samples.

### The stored mesh

In the complete vanilla store, 113.7 MB of 173.99 MB of detail vertices repeated polygon corners. The
per-polygon table took another 38.9 MB. [Detour's builder](https://github.com/recastnavigation/recastnavigation/blob/main/Detour/Source/DetourNavMeshBuilder.cpp#L367-L387)
keeps only the extra vertices. The two byte counts for each polygon suffice because both arrays are in
polygon order. Reconstructing the corner X and Z from the voxel alone changed 1,274 vanilla tiles and
8,933 Fullrest tiles. Cropping the border leaves a small rounded offset. Keeping that float once per
tile preserved every corner. The header could hold it after narrowing the polygon and vertex counts.

| Trial on every vanilla place, original input order | LZ4 output, decimal MB |
|---|---:|
| Original | 220.59 |
| First occurrence of a corner per vertex | 207.88 |
| XOR against reconstructed corners | 170.01 |
| Transpose mesh rows | 232.76 |
| Shuffle the bytes of floats | 252.77 |
| Half precision, lossy | 186.69 |
| Extra details, two counts and an extra offset | 151.51 |
| Same with a second, byte-shuffled disk layout | 143.78 |

The last 7.73 MB would require an extra pass in both directions. Keep one layout in RAM and on disk.
Rebuilding from source in version 10 changed the store keys. Expanding the compact meshes reproduced
all 201,755 vanilla entries and all 827,933 Fullrest entries in their original order within each place.

| All 3,111 vanilla places held in memory, one core | Median pass, ms | p99 place, µs | Worst place, µs |
|---|---:|---:|---:|
| Pack and compress | 484.78 | 960 | 2,144 |
| Reserve exact bytes | 476.17 | 943 | 2,238 |
| Also hand over the compressed buffer | 468.56 | 925 | 2,013 |
| Also write the table in place | 469.49 | 935 | 1,997 |
| Same with compact meshes | 260.82 | 466 | 1,036 |
| Expand, validate and sort | 163.45 | 305 | 798 |
| Without the buffer copies | 149.17 | 279 | 655 |
| Same with compact meshes | 116.03 | 207 | 481 |

Three passes to pack and five to unpack, alternating order, median p99 across passes. In the full profile
LZ4 took 0.23% of CPU time. A smaller store matters more on reload and for retained memory.

An independent graph comparison at three world offsets matched 1,145,970 nearest-point probes, graph
vertices, polygons, details and link admissions. For 60 passes of graph construction the forward pair of
medians was 29.12 → 25.24 ms in vanilla, 72.96 → 64.67 in Fullrest and 6.72 → 6.22 in Deep Waters. The
reverse pairs were 25.34 → 29.05, 64.93 → 72.34 and 6.09 → 6.77 ms.

Version 10 alone cost 1.1%, 1.0% and 1.8% in the polygon benchmark over six passes. The cold profile
still charged 32.6% to rasterization, 26.0% to opening ground and 11.1% to detail. In the water pass the
next trial removes repeated merges where a whole sheet lies above even the highest span.

### Rasterization and working buffers

The most frequent land row is a quadrilateral with one side on the diagonal of a heightfield square.
A plan for cutting it could be reused only where the horizontal coordinates were identical. All 58,226
vanilla triangles had distinct horizontal coordinates, as did 55,150 of 55,152 Fullrest triangles.

A flat strip across a stack has another saving. Where all the columns have a top strictly below
the new span and there are no holes in the pool to reuse, move those tops together. A touching
span still needs the ordinary merge. Keeping that check out of single-column fills mattered more
on the ordinary samples than the bulk copy saved.

| Rasterization and solids, one core, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Cut the first quadrilateral directly, best trial | 166.98 → 172 | 343.48 → 355 | 66 |
| Bulk insert, same code for a column and a row | 164.82 → 172.53 | 340.30 → 351.33 | 66.20 → 46.85 |
| Recognize the first pair of corners earlier | 164.91 → 164.93 | 341.01 → 338.61 | |
| Carry both height bounds and take the first cut unconditionally | 165.54 → 163.94 | 341.39 → 336.64 | 65.10 → 63.63 |
| Pack both signs of the heights into lanes for the minimum | 165.54 → 172.95 | 341.39 → 350.38 | 65.10 → 66.32 |
| Separate the column fill from the bulk check at compile time | 169.45 → 162.41 | 350.14 → 335.47 | 47.30 → 47.55 |
| Set X to the grid line where subtraction is exact | 161.56 → 161.64 | 335.70 → 337.36 | |
| Omit all vertical bounds tests, sample only | 161.71 → 162.95 | 334.19 → 338.21 | 48.17 → 48.58 |
| Truncate the preceding float instead of rounding up | 161.71 → 163.36 | 334.19 → 337.37 | 48.17 → 48.76 |

Neither forcing inlining nor setting a minimum bulk width of 4, 8, 16 or 32 columns improved both
ordinary samples. Checking individual rows for the last column and retaining the crossing indices
between strips also lost.

Land heights take one 16-bit word a column. Adding one to the first occupied voxel reserves zero
for an empty column. The maximum lower bound is 65,533. This saves 51,200 bytes per 160 × 160
field. Of 152 vanilla sheets entirely hidden by land, 131 lay below the whole field. Fullrest
had 141 of 183. A complete set of land columns proves that a sheet below the field cannot be seen.
At the other extreme 83 of 219 full sheets in vanilla, 82 of 192 in Fullrest and all 45 in Deep
Waters lay above every span. The merge there becomes three copies per column and a new top.

| Polygon stage, one core, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| One-based 16-bit land heights | 232.72 → 230.95 | 423.53 → 421.33 | |
| Build a separated sheet directly | 230.87 → 228.37 | 427.74 → 419.58 | 298.36 → 286.99 |
| Copy each column as a run | 228.93 → 228.80 | 418.96 → 415.97 | 288.24 → 268.97 |
| Skip sheets below complete land | 230.07 → 226.39 | 421.63 → 413.35 | |
| Write neighbours once | 226.37 → 225.87 | 416.51 → 413.29 | 268.94 → 264.08 |
| Also skip initialization before overwriting open floors | 226.07 → 223.70 | 412.80 → 410.40 | 263.91 → 263.45 |

Skipping redundant initialization of the solid arrays saved 0.9–1.6% in voxels and 0.4–1% in polygons.
Borrowing the lower bounds on bare land saved 0.44% in voxels but cost 1.2% in polygons. Scanning for
the minimum land height took longer than checking coverage. Extending the sheet while checking
separation cost 0.4% in vanilla and would copy the start twice on failure. Interleaving the first erosion
pass with the joins gave 96.99 → 96.82, 225.36 → 224.45 and 146.44 → 146.48 ms on opening alone.

### The place index

The file already held the sorted keys and place numbers separately. Combining them on load took
24 bytes per entry and writing them needed two extra arrays. Keeping them separate takes 20 bytes.
A [fan-out table](https://git-scm.com/docs/gitformat-pack) in memory bounds binary search by the
high bits of the key. Four to eight keys per prefix on average cost one to two bytes per key. The
table is derived in order from the keys and occupies no space on disk. A long run with the same
prefix still has logarithmic search.

| Whole index, one core, original → split arrays | Vanilla | Fullrest |
|---|---:|---:|
| Construct, ms | 9.56 → 8.99 | 45.27 → 42.03 |
| Write, ms | 0.40 → 0.11 | 3.13 → 0.69 |
| Parse, ms | 0.53 → 0.26 | 2.76 → 1.37 |
| Build prefix table, ms | 0.31 | 1.27 |
| Look up, ns | 77.0 → 69.8 | 107.6 → 99.1 |
| With prefix table, ns | 18.1 | 22.4 |

The queries included all stored keys and one missing key per five stored entries. Halving the
number of prefixes took 21.8 and 25.5 ns per lookup. Doubling it took 16.2 and 19.2 ns, but could
consume the space saved by removing padding. Linear search in short runs saved a further 3–4 ns
at the cost of another search path. The release benchmark including the cache and pack search took
100.8 → 74.1 ns for a hit and 16.90 → 11.00 µs to load a place, ten runs in alternating groups.

### Cutting both edges together

The compiler divided two fractions together but interpolated the two endpoints separately.
The strip holds each crossing as a horizontal position and a height. Interpolating both pairs in
one SIMD register preserves each edge's direction and the rounding from the previous column.
Duplicating the horizontal distances after subtraction gave 161.45 → 159.38 ms in vanilla and
335.44 → 330.74 in Fullrest in an isolated replay. Duplicating before subtraction gave 161.01
and 334.29 ms. Swapping the lanes or keeping the bounds in a vector did not improve the result.

The release binary retired 1.72% and 1.78% fewer instructions for voxel construction. Cycles fell
0.45% and 0.24%. A change that small did not stand out on one core. On 16 threads the same work
took 268.79 → 265.58 ms in vanilla, 568.50 → 564.13 in Fullrest and 183.07 → 171.03 in Deep Waters.
Those are medians of ten passes, five each way. Each worker built the entire sample.

Skipping the initial clear of newly added lower spans cost 1.3% in Fullrest. A separate bulk path
for entirely empty rows gave 164.05 → 162.56 and 335.82 → 335.64 ms. In a repeat it gave
159.36 → 160.77 and 331.47 → 334.56. Checking just one end first or using a library search
instead of a loop also lost. Keep only the bulk path for columns with existing tops.

A gap above the walker's head precludes reaching a second floor on that side unless the walker
can climb higher than its own height. A trial with only one candidate per side saved 3.8% and 5.5%
on the samples but missed that case. For a floor at 10, a step of 5 and height 3, both 9 and 15
in the neighbouring column can decide the ledge. Keep the loop for short walkers.

| Ledge check, opening alone, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Reference | 97.27 | 223.21 | 144.97 |
| Test for an ordinary walker first | 94.98 | 218.67 | 142.18 |
| Compare the next ceiling with the limit | 97.95 | 224.07 | 144.75 |
| Exit after the first floor for ordinary walkers | 94.70 | 215.52 | 141.80 |
| Specialize the entire column | 95.20 | 217.60 | 140.44 |

The whole polygon stage took 223.71 → 222.22, 409.56 → 404.46 and 256.77 → 253.52 ms over
six alternating passes.

### One buffer for a place

Each mesh formerly needed its own allocation when a place was read. A place now owns one index
and one aligned buffer. The index holds a key and a borrowed block. A tile of play's own gives
its buffer straight to the pack. The cache lends the tile along with the lifetime of that pack.

| Load the complete set of places in memory, five passes | Vanilla, ms | p99, µs | Fullrest, ms | p99, µs |
|---|---:|---:|---:|---:|
| One allocation per mesh | 116.40 | 206 | 571.95 | 351 |
| Also read the table in place | 116.52 | 206 | 571.76 | 349 |
| One aligned buffer per place | 108.30 | 192 | 532.08 | 325 |
| Align on disk and retain the decompressed input | 105.24 | 188 | 516.65 | 317 |

Keeping the input would keep the disk table as well as the key index. It cost 4.6 MB and 18.6 MB
more in memory and added 121,265 and 535,385 compressed bytes respectively. Keep the exact disk
layout and align as each mesh is validated. In the release benchmark the reference, compact tiles
and compact tiles in one buffer took 16.78, 11.17 and 8.18 µs per 90-tile place. The corresponding
cache hits took 100.86, 74.06 and 72.70 ns.

### Clipping before the index conversion

In a four-by-four field, a triangle reaching 2³¹ columns out of the field covered 12 cells of
the expected 16. Its end had already been converted to an integer when clipping began. Bound
the row and column indices in floating point. A column coordinate strictly between −1 and zero
must still truncate to zero. Heights and swimming depths likewise need their range checked
before narrowing. A span of 2³¹ vertical voxels had passed the height check.

| Rasterization with span assembly, one core, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Reference | 162.75 | 333.66 | 47.75 |
| Saturate both column indices | 163.19 | 335.58 | 48.24 |
| Clip each at just one end after excluding rows outside | 161.87 | 331.94 | 47.30 |
| Repeat reference, five passes | 160.57 | 332.31 | 47.26 |
| Compare the two floors for the single-column shortcut | 160.18 | 331.73 | 47.37 |
| Compare the truncated integers instead | 159.64 | 332.32 | 47.64 |

Keep the floor comparison. The difference is small. The reason to keep the change is the
range guarantee. All three captures agreed on every span and land height.

The corpus took its sample and benchmark identity from the ground key. Raising the tile format
version changed both for identical geometry. The ground retains its own version. Adding or removing
a door link now changes the graph benchmark's input label alone. The other stages never use it.

### Empty stores after clipping and packing

Each pair of release harness runs started with a fresh store on disk. Reversing the order in
every second pair kept either version from always going first. The harness reported preparation
through the last write. The peak RSS and page faults cover the entire run.

| Profile | Workers | Pairs | Wall, s | Less time | CPU, s |
|---|---:|---:|---:|---:|---:|
| Vanilla | 31 | 4 | 15.79 → 15.09 | 4.4% | 451 → 431 |
| Fullrest | 31 | 2 | 88.38 → 84.76 | 4.1% | 2,503 → 2,412 |
| Vanilla | 15 | 2 | 23.73 → 22.97 | 3.2% | 352 → 341 |

| Profile | Workers | Peak RSS, MiB | Highest peak, MiB | Minor faults, millions |
|---|---:|---:|---:|---:|
| Vanilla | 31 | 1,372.9 → 1,373.7 | 1,373.6 → 1,375.3 | 9.48 → 8.99 |
| Fullrest | 31 | 3,640.4 → 3,589.2 | 3,667.4 → 3,600.6 | 61.50 → 60.28 |
| Vanilla | 15 | 1,257.9 → 1,252.1 | 1,258.0 → 1,252.2 | 13.90 → 14.06 |

The long Fullrest room fell from 15.75 to 14.24 s. A profile with the store in memory took 14.53 s,
411.35 CPU seconds. Rasterization, opening ground, height detail and regions accounted for 33.87%,
25.15%, 11.46% and 7.50% of CPU samples. The tile bytes dropped substantially more than the peak
RSS. Millions of minor faults remained even with no major faults in these runs. A sample of the
faulting instructions can distinguish writes into new working memory from reading mapped files.

### Reusing working memory within a place

In 28,667 samples of minor faults, 45.17% came from filling the solid span pool and 42.57% from
writing the neighbours of open floors. A release harness experiment changed the allocator for the
process alone. Raising the trim threshold to 8 MiB took vanilla from 9.28 million faults and
15.33 s to 1.36 million and 14.27 s. Also raising the threshold for separate mappings to 8 MiB gave
0.49 million and 14.42 s. Those settings would change what the whole game keeps in memory.

Instead, give each place one builder and release its buffers with it. These trials ran two passes in
opposite orders per configuration with a memory-backed store on 31 workers. Each emitted the same
version 10 payloads.

| Buffers retained in the trial | Wall, s | CPU, s | Peak RSS, MiB | Minor faults, millions |
|---|---:|---:|---:|---:|
| None | 15.10 | 432.62 | 1,373 | 8.78 |
| Solid spans | 14.82 | 433.58 | 1,404 | 5.14 |
| Open field | 14.61 | 434.67 | 1,399 | 4.90 |
| Both | 14.23 | 428.83 | 1,412 | 1.59 |
| Both plus ceilings, vertices and areas | 14.27 | 430.46 | 1,428 | 1.58 |

On 15 workers the same two buffers gave 22.77 → 21.86 s in vanilla, 13.45 → 1.55 million faults.
One Fullrest pair on 31 workers gave 85.31 → 77.44 s and 65.61 → 7.49 million. Keep those two
buffers. Only the first row of the open field needs clearing when there is an interior. The other
rows, including the final sentinel, are written as they are opened.

### Rounding the span endpoints

The next profile put 33.73% of samples in rasterization, 25.26% in opening ground, 11.62% in height
detail and 7.75% in regions. It took 13.27 s and 398.69 CPU seconds with a memory-backed store.
Converting the two bounds of a voxel span took the largest share of the samples within rasterization.
The following six-pass medians include building the solid field. All variants reproduced the same
spans and land heights on all three captures.

| Rasterization and solid field, ms | Vanilla | Fullrest | Deep Waters |
|---|---:|---:|---:|
| Scalar conversion | 159.96 | 331.91 | 41.97 |
| Start each extent at the two limits | 162.03 | 336.48 | 42.30 |
| Round the lower and negated upper down together | 164.56 | 341.58 | 42.83 |
| Scale together and round the upper alone | 161.89 | 335.48 | 42.36 |
| Blend after rounding | 166.21 | 344.46 | 43.10 |
| Also subtract the bottom in parallel | 165.83 | 343.98 | 42.73 |
| Pair the row intersections as well as the column intersections | 159.80 | 330.73 | 42.20 |
| Fill all four row corners together | 159.79 | 331.16 | 41.96 |
| Both row changes | 160.18 | 331.64 | 42.28 |

Keep the scalar conversions. Neither row change gave a consistent improvement.

### The combined result

The [empty-store comparisons and CPU counters](research/2027-01-01-cold-navigation-builds.md#builds-with-an-empty-store)
use `f8a156e0c7` as the baseline. Across four vanilla pairs and two Fullrest pairs on
31 workers, preparation fell 10.1% and 11.6%. The two vanilla pairs on 15 workers saved 8.1%.
The old and new digests differed as expected from the format change. Each version gave its own
digest and payload size on every run, including both worker counts.

| Profile | Retained per place, median bytes | p99 bytes | Maximum bytes |
|---|---:|---:|---:|
| Vanilla | 86,425 → 50,249 | 680,493 → 356,499 | 1,652,207 → 939,786 |
| Fullrest | 106,857 → 62,253 | 1,172,876 → 608,845 | 10,689,923 → 5,735,035 |

The allocation counter started with the compressed bytes already in memory. The old reader copied
that input, decompressed it and allocated two tables and one buffer per tile. The new reader allocates
the decompressed input, a table and one buffer for the aligned meshes. Counts and bytes requested
matched those totals over 3,111 and 11,387 place files.
