# Performance

How the ray tracer's frame is measured, what the drivers do with it, what is still open, and what was tried and refused.
The figures are in the dated notes of `docs/research/`, and a kept change's own numbers are in its commit.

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
  (`docs/research/2026-11-01-windows-tests-over-ssh.md`). It runs in one of two clock states, `upscale` at 2.2 ms or at
  3.2 with the trace half as long again: a run is held against one in its own state
  (`docs/research/2026-12-29-gpu-pipeline.md`).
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
  ray query stack is 2048 bytes and caps nothing (`docs/research/2026-11-15-radv-wave-tiers.md`).
- **What RADV gives a wave is a register or two past its demand, and not the demand's tier**: a stage within three of a
  tier's edge is on it.
- **RADV rebuilds the top level whole** every frame something moves, and its update costs its build; one built for a
  fast build traces no slower there. One that allows an update holds no half-size node, so none allows it there.
- **RADV stacks a launch's ray queries in scratch memory and a dispatch's in shared memory**: the fog's rays ran a third
  shorter as dispatches (`docs/research/2026-12-29-gpu-pipeline.md`).
- **RADV carries a ray query's two intersection records from one traversal into the next**, twelve registers through
  every loop a traversal stands in; no module can say them dead (`docs/research/2026-12-03-radv-ray-query-fields.md`).
- **AMD's Windows driver steps a kernel between register tiers** (96, 112, 128, then 141–145, 177, 190–193, 256): a peak
  past about 126 goes to 145. The trace's stages run 32-lane waves, the denoiser and the upscaler 64. It unrolls a
  stage's rays whatever `[[dont_unroll]]` asks, and holds no scratch, so registers and shared memory are what there is
  to lower (`docs/research/2026-11-13-amd-integrated-register-tiers.md`).
- **AMD's Windows driver moves a tier for the order a resolve reads in**, the colours ahead of the rows read past the
  stack, where RADV's demand moves by one or two (`docs/research/2026-12-03-resolve-order-registers.md`).
- **NVIDIA's compiler trades registers for shared memory**: 96 registers with 4 kB shared ran 11–18% longer than 128
  with 384 bytes. An NVIDIA kernel is judged by its time, and a regression its compiler chooses by the frame: no shape
  of a stage keeps both drivers at their best (`docs/research/2026-11-14-nvidia-register-spills.md`).
- **A stage's registers peak in `resolve`, the ground stack's loop and the gather**, not at its rays; what rides the
  stack's loop untouched sets the tier (`docs/research/2026-11-15-mod-maps-registers.md`).
- **The handheld's memory traffic outdoors is two thirds the landing's, the bounce's and the air's rays**; a load a
  pixel taken out of a stage is worth its bytes at 60 MB a millisecond
  (`docs/research/2026-12-03-frame-memory-traffic.md`).
- **A tuple with maps costs the bounce on both cards, whatever the pixels wear**: vanilla under the whole tuple's
  kernels ran its bounce 26–42% longer.

## Open

| idea | evidence | state |
|---|---|---|
| The trace's stages over two tile lists, with a mapped solid and without | the Repack runs every stage's `maps` tuple for ten mapped instances | not tried; the eye's stage cannot be split, and a scene mapped throughout pays the second dispatch |
| The direct stage's second lamp ray | `direct` +48% in the guild on the AMD iGPU since the lamps' two strata (`1d7d4140ec`) | not read off the driver's code yet |
| RADV's landing with a relief, one register from ten waves | its peaks stand in the ground stack's loop and the laid maps' point | not found |
| `direct` with no sea on AMD's Windows driver | 126 registers where the tuple with a sea holds 112, in the guild's largest zone | not tried: nothing reads that driver's code |
| The bounce's and the landing's reads back | each loads a record more than once, 0.1 ms of the handheld's frame | not tried: each was put there for a register tier |
| The air's froxel rays shared between frames | they read as much memory as the bounce at dawn | a look's decision, not tried |
| A resolve's own registers with a relief | the PBR stack's `direct` and `bounce` are given 10 past their demand | not tried |
| A guard on `record.mBounceLobe` around the lobe's load and store (`lib/bounced.glsl`) | a tuple without maps compiles the store away already | waits on mapped content on the handheld |
| The water stage's scalar spills; the sprites' composite's four spilled registers | 65–70 spilled SGPRs in every water tuple on RADV | not tried |
| A coarser alpha level for the indirect rays' cutout tests | every cutout opaque bounds it at 6–7% of the handheld's frame; cutouts solid for the landing alone moved most pictures | not tried |
| 64-lane trace workgroups | a Turing or Ampere SM's 16-block cap binds the kernels under 128 registers | needs such a card |
| The à-trous edge stop states its departure, or matches SVGF | — | an `./omw release noise --ab` suite decides |
| NVIDIA's checkpoints on by default | — | their cost on a bench |
| The cell ring adopts by a budget | — | only if a cell's arrival measures a worst frame |
| A staging ring, with DeviceScene recording across submits in its builds | — | for a host peak and a submit length no run has measured yet |

## Refused

Each measured unless it says otherwise; not to be tried again without a new reason.

- **Distant statics merged into one bottom level a cell**: faster on the handheld and slower on the AMD iGPU, and the
  pictures move, since a merged hit rounds otherwise.
- **Landings sorted by where they hit**: the handheld's landing −4.5 to −6.7%, the desk's +9–10% outdoors.
- **The landing resolved once off whichever images hold its hit**: NVIDIA 14–18% slower on the mapped contents.
- **The layers' frame made again past the stack in every tuple with maps**: the Repack's bounce +6.6–9.5% on AMD; kept
  only where the scene has a relief.
- **Stores ahead of a traversal that gain no wave**: the eye's hit ahead of its resolve, the eye's ray start made again
  past it, the placement's row read again past the stack, the material's fields grouped by where a hit reads them, a
  relief site's axes made again at the lights, a shadow ray held as a narrow record
  (`docs/research/2026-11-09-passage-record.md`).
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
  wavelet level to +2.7% (`docs/research/2026-12-29-gpu-pipeline.md`).
- **The wavelet's first level's tile with its normals packed**: ten waves on RADV for eight, and the level +10.6% on the
  handheld, to +4.9% on the desk.
- **The instance's row split in two**, what a candidate reads apart from what a hit does: no card moved.
- **A ray query's candidate read without asking its type**: the desk's `direct` to −5.5% and the handheld's frame −0.2%,
  the AMD iGPU's guild +0.5% (`docs/research/2026-12-29-gpu-pipeline.md`).
- **`SkipAABBs` on every ray query**: the handheld's frame +0.5%, the desk level, the AMD iGPU 0.6–1.0% shorter, about
  its noise.
- **The sprites' composite as a compute dispatch**: `puffs` +1 to +3% on the handheld.
- **The fog's scatter pass in 64-lane blocks**, pinned to 32 lanes or left to the driver: 3% longer on the handheld and
  11% on the AMD iGPU than a block of 32.
- **A fence per acquire slot in the presenter**: the wait moved into `vkQueuePresentKHR`.
- **One moon ray a froxel where the sun is down**: the moons fall under `FOG_SHAFT_FLOOR` at dawn already.
- **Scene instances made by the cell preloader**: 3 ms off a crossing's worst frame for 650 MiB
  (`docs/research/2026-11-09-instance-preloading.md`).
- **Capping the shadow ray's nearest search where the penumbra saturates** (analysis): an open ray then walks two
  traversals, and open sky rays are most of them at noon.
- **The peel's queue in workgroup shared memory**: fewer registers in `panes` on RADV, but the shared memory caps its
  waves, and the eye's stage falls from eight or nine to five (`docs/research/2026-11-30-stage-records-and-stores.md`).
  **Its last slot cleared as a turn takes its nearest**: the compiler held it constant already.
- **The fog's reprojection coordinate made past its rays**, **`media`'s eye ask made again past its column**: no
  register fewer on RADV.
- **One texture point a ground stack**: a layer's own transform is the row's, held by two tests, and no zone moved.
  **Its own sheet's point made again past its layers**: no kernel fewer
  (`docs/research/2026-12-03-resolve-order-registers.md`).
- **The sprites' emitters as a compute dispatch, a texture's mean a fact of its arrival** (analysis): sixty-four fetches
  of a coarsest level against a new field of every texture's record.
- **The fog's small fetches spared** (analysis): the texture cache serves them.
- **The eye's own solid's surface channel left to the direct stage**, a store and a load a pixel fewer: `direct` goes up
  a register tier on RADV on vanilla (`docs/research/2026-12-03-frame-memory-traffic.md`).
- **Declined untried**: `FFX_HALF` in the upscaler (moved a still picture, `fsrcallbacks.glsl`); `fsr accumulate` under
  112 registers (AMD's own code, kept as it came); the wavelet's divisions as reciprocals (it rounds otherwise); sorting
  `SceneDesc::orderLights` (the order is the one the frame needs, `docs/research/2026-10-22-light-ordering-share.md`);
  `[[dont_unroll]]` on the clamp's square (the shared memory sets its waves).

## Decisions

- **RADV's ray query records are Mesa's to say dead, and the handheld runs its stock driver**: sixteen lines in
  `lower_rq_initialize` free the registers, a proposal for Mesa's tracker
  (`docs/research/2026-12-03-radv-ray-query-fields.md`, which holds the diff). Refused: a patched driver on the
  handheld, a build nobody plays under; a second query or `rayQueryTerminateEXT` in the modules, neither of which writes
  the records.
