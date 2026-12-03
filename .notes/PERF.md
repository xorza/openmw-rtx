# Performance

Where the ray tracer's frame stands, how it is measured, what is still open, and what was tried and refused. The
figures behind each line are in the dated notes of `docs/research/`, and a kept change's own numbers are in its
commit.

## Hosts and method

- **Desk** (a high-end NVIDIA laptop GPU): `./omw release bench --window=false` at 1920x1080, the default suite, three
  legs a side in turn after a warm-up leg a side, each run ending the turn. A/A: frame within 1%, a zone within 1–2%,
  p99 within 15%. Its host rows move 10–20% between identical runs, so a host change is judged on the other two.
- **Handheld** (AMD, RADV, its clock held): built in the release container, staged and run by `./omw release remote`,
  1280x800, 300 frames, legs turn about in one session, the two sides one binary with a set of shaders each
  (`--shaders=<dir>`) where the change is a shader's. A/A: frame within 0.1% and a zone within 0.2% inside a session,
  a zone within 0.7% across two (`docs/research/2026-12-01-media-water-sprites.md`); p99 within 2%.
- **AMD iGPU** (a low-end integrated GPU, AMD's Windows driver): native MSVC release of the harness alone, built and
  run by `./omw release remote`, each desk tree in a clone of its own folder's name there (`Projects\openmw-base`
  beside `Projects\openmw`, made once as a `git clone` with its `out\deps` linked to the first's), so an A/B of two
  trees builds neither again. A run needs the logged-on session, so a job is a script a scheduled task starts there;
  over SSH a run compiles its pipelines and logs their registers but makes no swapchain
  (`docs/research/2026-11-01-windows-tests-over-ssh.md`).
  `bench --size=1280x720 --window=false --frames=200`, two rounds. A/A: frame within 0.3–0.8%. A shader set's cold
  compile is four minutes, a warm vanilla leg 55–85 s; a build beside a run moved a frame by 48%.
- **One binary a host, a shader set a side**: `--shader-source` reads a folder's modules, which compile to the shipped
  ones' code on every driver, so a shader candidate is a folder and no build. The desk builds every side's set; each
  host reads a desk-built set as its own (every zone within 0.3%).
- **RADV on the desk**: Mesa's `amdgpu` drm-shim (`../mesa/build-shim/`, Mesa's own tree built with `-Dtools=drm-shim -Dvulkan-drivers=amd`), `AMDGPU_GPU_ID` naming the handheld's
  chip: `bench --frames=1 --pipeline-code` compiles every pipeline for that card in six seconds, and the kernel
  ceilings' test runs under it in ten. `./omw kernels --liveness=<dir>` over that folder gives each kernel's peak
  and what rides each loop untouched, off ACO's IR.
- **What a kernel holds** is the driver's own answer, printed a pipeline a line in a run's log; its code is
  `--pipeline-code=<dir>`. The census (`shot`, `--pipeline-code`) runs the modules that count, which hold up to 17
  registers more than the shipped ones `bench` runs.
- **A patched Mesa beside the stock one** shares its cache UUID where both are one commit: a run under it starts
  with Mesa's disk cache off (`MESA_SHADER_CACHE_DISABLE=true`) and the set's pipeline cache folder removed, or it
  is handed the stock driver's kernels (`docs/research/2026-12-03-radv-ray-query-fields.md`).
- **What a zone reads of the card's memory** is RADV's own counter, `bench --counters` (`VRAM read size`), at the
  profiling clock: its bytes are the frame's and its times are not. A zone a frame opens more than once (a bounce
  ray's stages past the first ray) reads a run of it and not the frame's sum.
- **The AMD iGPU's own profile names the PBR stack.** A vanilla leg there reads a profile made for it
  (`--replace=config --config=<folder>`): the PBR profile's `openmw.cfg` with Morrowind's data folder alone.
- **Build RAM peaks**: the desk's release harness from nothing 16.6 GiB (35 min cold, 4 min on a warm compiler
  cache), the debug flavour with its tests 16.5 GiB; the AMD iGPU's harness 13.5 GiB. One build at a time.

## Where the frame stands

The modules of `c83efc723c` (a mod's maps read, `HAS_MOD_MAPS`) against `f3793d01bf`, one binary a host; frame median
ms, the handheld one leg a side, the desk three, the AMD iGPU two.

| content | place | handheld | desk | AMD iGPU |
|---|---|---|---|---|
| vanilla | ship | 86.89 → 82.04 (−5.6%) | 5.84 → 5.64 (−3.4%) | −1.0% |
| vanilla | ship-dawn | 101.13 → 94.98 (−6.1%) | 6.31 → 6.02 (−4.6%) | −1.8% |
| vanilla | guild | 54.96 → 53.07 (−3.4%) | 5.09 → 5.08 | −1.0% |
| PBR | ship | 99.83 → 97.74 (−2.1%) | 6.78 → 6.73 (−0.8%) | 0.0% |
| PBR | ship-dawn | 118.13 → 117.57 (−0.5%) | 7.30 → 7.22 (−1.1%) | −1.6% |
| PBR | guild | 66.14 → 64.53 (−2.4%) | 6.22 → 6.25 (+0.5%) | −2.7% |
| M[FR] | ship | 119.26 → 114.17 (−4.3%) | 7.31 → 7.34 (+0.5%) | +0.6% |
| M[FR] | ship-dawn | 134.74 → 130.71 (−3.0%) | 7.69 → 7.70 | −1.3% |
| M[FR] | guild | 82.43 → 76.40 (−7.3%) | 6.38 → 6.32 (−0.9%) | −3.8% |

Since then the fog's scatter asks its rays at one traversal site (`cd7d4b58a9`) and the layers' stage asks a hit's
opacity before it resolves it; neither moved a picture.

**The branch `perf-rtx-renderer` (`0da2e32e21`) against `178dfed25c`**: three orders of the resolve and the eye's
stage naming its solid's class without a read back, a shader set a side, two legs a side on the handheld and the
AMD iGPU and three on the desk (`docs/research/2026-12-03-resolve-order-registers.md`,
`docs/research/2026-12-03-frame-memory-traffic.md`). Frame median, ms, the orders and then the class's naming:

| content | place | handheld | AMD iGPU |
|---|---|---|---|
| vanilla | ship | 82.99 → 82.97 → 82.71 (−0.3%) | 54.24 → 54.22 → 54.26 |
| vanilla | ship-dawn | 98.36 → 98.46 → 98.23 (−0.1%) | 62.26 → 62.41 → 62.31 |
| vanilla | guild | 53.00 → 53.00 → 52.79 (−0.4%) | 41.35 → 41.06 → 40.78 (−1.4%) |
| PBR | ship | 96.37 → 95.56 → 95.35 (−1.1%) | 61.10 → 60.75 → 60.57 (−0.9%) |
| PBR | ship-dawn | 114.27 → 113.52 → 113.28 (−0.9%) | 70.89 → 70.07 → 69.77 (−1.6%) |
| PBR | guild | 64.53 → 64.18 → 63.98 (−0.9%) | 47.47 → 46.78 → 46.60 (−1.8%) |
| M[FR] | ship | 105.67 → 105.59 | 67.85 → 66.77 (−1.6%) |
| M[FR] | ship-dawn | 121.08 → 120.97 | 79.47 → 78.75 (−0.9%) |
| M[FR] | guild | 71.21 → 71.15 | 55.48 → 54.64 (−1.5%) |

The third figure is the second less what the naming's own A/B took off, in another session. The desk: every row
within the spread of its legs but `trace` in the mapped guilds, −2%.

- **The handheld's `trace` with a relief** runs nine waves for eight, −6.1 to −7.1%, and −0.22 to −0.25 ms more on
  every content for the two loads a pixel the naming took out.
- **The AMD iGPU's `landing`** is 4.6 to 6.4% shorter on the PBR stack and the Repack and its PBR guild's `panes`
  13%; its `trace` 1.6 to 4.0% for the naming.
- **AMD's Windows driver took the maps' change unevenly**: `direct` −3.9 to −7.0% under a sky and +3.2% in the vanilla
  guild (96 → 109 registers), `landing` +1.0 to +4.1% on vanilla and at the ship, `panes` +2.2 to +4.4% on vanilla,
  `water` +4.7% at the Repack's ship; `bounce` and `trace` down elsewhere.
- **Tours of the desk** (`3234741bbe`), median over places and worst frame: vanilla with both expansions 93 places,
  no fault, 1.21 and 77.9 ms; the Repack 155 places, 2.11 and 247.4 ms; the PBR stack 93 places, 1.36 and 71.7 ms.
  Their faults are in `.notes/ISSUES.md`. A vanilla tour names both expansions on its line
  (`--content=Tribunal.esm --content=Bloodmoon.esm`): the profile names Morrowind alone, 81 places.
- **Tours of the branch's tip** (`d338fdf2cc`), a tour's own sample, 25 legs on vanilla and the PBR stack and 40
  on the Repack, none with a fault: the median over the legs of a leg's median and of its p99, and the worst frame,
  ms.

  | machine | vanilla | PBR | Repack |
  |---|---|---|---|
  | desk | 1.22, 1.58, 30.0 | 1.38, 1.96, 30.3 | 2.31, 3.29, 230.4 |
  | handheld | 15.51, 21.26, 126.7 | 18.21, 23.92, 140.3 | 19.39, 26.88, 487.8 |
  | AMD iGPU | 17.07, 26.05, 144.1 | 19.76, 27.24, 193.4 | 24.36, 36.69, 342.9 |

  Every worst frame is the host's at a land leg, the game's update and the interface and no zone of the device:
  the handheld's 487.8 ms is interface 276.9, update 144.4 and finish 34.4, the AMD iGPU's 342.9 update 180.7 and
  interface 123.0. A land leg's p99 runs 71 to 100 ms on the two small machines where a room's runs 17 to 33. The
  Repack peaks at 6.3 GiB of the handheld's memory with none swapped and at 10.5 GiB on the AMD iGPU with 8.0
  not resident; its four refusals are the expected ones.
- **Every host is GPU-bound**: the host's walk, place and upload are under 1 ms on the desk and 5 ms on the handheld.
  The AMD iGPU's host runs at about 3.5 times the handheld's CPU time (update 23.4 ms at the ship), which costs no
  frame under its GPU's 115 ms yet.

## What the drivers do

- **RADV caps a kernel's waves by its shared memory as by its registers**: a workgroup's bytes rounded up to 1024, and
  65536 over that many workgroups a compute unit — 11264 bytes run 6 waves a SIMD, 9216 and 8192 run 8, 7168 and 6144
  run 10, 5120 run 12, 4096 run 16 — and the registers the driver reports are then that wave count's budget. A
  stage's ray query stack is 2048 bytes there and caps nothing (`docs/research/2026-11-15-radv-wave-tiers.md`).
- **RADV rebuilds the top level whole** every frame something moves, and its update costs its build; a top level
  built for a fast build traces no slower there.
- **AMD's Windows driver steps a kernel between register tiers** (96, 112, 128, then 141–145, 177, 190–193, 256): a
  peak past about 126 goes to 145. The trace's stages run 32-lane waves, the denoiser and the upscaler 64. It unrolls a
  stage's rays whatever `[[dont_unroll]]` asks, and holds no scratch, so registers and shared memory are what there
  is to lower (`docs/research/2026-11-13-amd-integrated-register-tiers.md`).
- **NVIDIA's compiler trades registers for shared memory**: 96 registers with 4 kB shared ran 11–18% longer than 128
  with 384 bytes. An NVIDIA kernel is judged by its time, and a change that frees registers there is measured before
  it is believed. A regression its compiler chooses is weighed by the frame: no shape of a stage keeps both drivers
  at their best (`docs/research/2026-11-14-nvidia-register-spills.md`).
- **A stage's registers peak in `resolve`, the ground stack's loop and the gather**, not at its rays; what rides the
  stack's loop untouched sets the tier (`docs/research/2026-11-15-mod-maps-registers.md`).
- **RADV carries a ray query's two intersection records from one traversal into the next**, twelve registers
  through every loop a traversal stands in, since its lowering of `rayQueryInitializeEXT` resets two of their
  fields: the eleven of `2026-11-15-radv-wave-tiers.md`. Said dead there, in Mesa's tree, `panes` holds 12 to 18
  fewer and three of its tuples run five waves for four; no module can say it
  (`docs/research/2026-12-03-radv-ray-query-fields.md`).
- **What RADV gives a wave is a register or two past its demand, and not the demand's tier**: `direct` at 93 and
  at 95 before scheduling is given 96, at 94 with one more value held 112; the landing with a relief at 95 is
  given 112. A stage within three of a tier's edge is on it.
- **AMD's Windows driver moves a tier for the order a resolve reads in**: the colours ahead of the rows read past
  the stack took `panes` with the maps from 233 to 192 and the landing with a relief from 109 to 96, where RADV's
  demand moved by one or two.
- **A frame on the handheld reads 1.1 to 1.5 GB of the card's memory outdoors, two thirds of it by the landing, the
  bounce and the air's rays**, whose first-level cache answers half their loads; the eye's stage reads 11 MB. A
  load a pixel taken out of a stage was worth its bytes at 60 MB a millisecond
  (`docs/research/2026-12-03-frame-memory-traffic.md`).
- **A tuple with maps costs the bounce on both cards, whatever the pixels wear**: vanilla under the whole tuple's
  kernels ran its bounce 26–42% longer.

## Open

| idea | evidence | state |
|---|---|---|
| The clamp's tile keeps each surface as its channel packs it, decoded where a short history reads it (`lds1`) | the default clamp declares 10816 bytes and runs 6 waves on RADV | RADV 9216 bytes and 8 waves; handheld flat to +2.5%, desk +2.1 to +8.0%. The AMD iGPU pending; `lds2`–`lds4` no better |
| The wavelet's first level's tile with its normals packed | `atrous` declares 8064 bytes and runs 8 waves on RADV; 6912 would run 9 | waits on the AMD iGPU's answer for `lds1` |
| The wavelet's first level's taps as a loop the driver keeps | 25 taps unrolled into 8568 instructions, 81 registers at 64 lanes (five waves, six at 80) | not tried: whether its registers or its shared tile set its waves is not measured |
| The one-field shadow filters walk their taps in a loop the driver keeps | 93–95 registers on AMD where the two-field ones hold 40–46 | not tried |
| The trace's stages over two tile lists, with a mapped solid and without | the Repack runs every stage's `maps` tuple for ten mapped instances: its bounce 12.6 ms where vanilla's runs 8.7 on the AMD iGPU | not spiked; the eye's stage cannot be split, and a scene mapped throughout pays the second dispatch |
| The direct stage's second lamp ray | `direct` +48% in the guild on the AMD iGPU since the lamps' two strata (`1d7d4140ec`) | not read off the driver's code yet |
| RADV's landing with a relief, one register from ten waves | 95 before scheduling, given 112; its peaks stand in the ground stack's loop (95, 94, 93) and the laid maps' point (92) | not found: the colours' and the dark map's orders took it from 96 |
| `direct` with no sea on AMD's Windows driver | 126 registers where the tuple with a sea holds 112: the guild's largest zone, 7.4 to 9.1 ms | not tried: nothing reads that driver's code |
| The bounce's and the landing's reads back | the bounce's stage loads its record three times and the landing the bounce's hand-over twice, a load of 16 bytes a pixel each, 0.1 ms of the handheld's frame by the eye's stage's two | not tried: each was put there for a register tier |
| The air's froxel rays shared between frames | 156 to 295 MB read and 10 to 17 ms of the counters' frame on the handheld, as much as the bounce at dawn | a look's decision, not spiked |
| A resolve's own registers with a relief | the PBR stack's `direct` at 128 on a demand of 118, its bounce at 112 on 100 | not tried |
| A guard on `record.mBounceLobe` around the lobe's load and store (`lib/bounced.glsl`) | a tuple without maps compiles the store away already | waits on mapped content on the handheld, whose `bounce` and `landing` decide it |
| The water stage's scalar spills; the sprites' composite's four spilled registers | 65–70 spilled SGPRs in every water tuple on RADV | not tried: 1.5–2.4 ms and under 0.1 ms on the handheld |
| A coarser alpha level for the indirect rays' cutout tests | every cutout opaque (picture wrong) bounds it: handheld frame −6.9% at the ship, −6.1% in the guild; cutouts solid for the landing's rays alone moved 45 of 70 pictures | not tried |
| 64-lane trace workgroups | at 128 registers a Turing or Ampere SM's 16-block cap binds the kernels under 128 | needs such a card |
| The à-trous edge stop states its departure, or matches SVGF | — | an `./omw release noise --ab` suite decides |
| NVIDIA's checkpoints on by default | — | their cost on a bench |
| The cell ring adopts by a budget | — | only if a cell's arrival measures a worst frame |
| A staging ring, with DeviceScene recording across submits in its builds | — | for a host peak and a submit length no run has measured yet |

## Refused

Each measured unless it says otherwise; not to be tried again without a new reason.

- **Distant statics merged into one bottom level a cell**: the handheld −5.2% at the ship, but the AMD iGPU +5.5% at
  noon, and the pictures move, since a merged hit is intersected in the structure's space and rounds otherwise.
- **Landings sorted by where they hit**: the handheld's landing −4.5 to −6.7%, the desk's +9–10% outdoors; a path for
  RADV alone would buy 1–2% of its frame for a pass, a list and a vendor switch.
- **Opacity micromaps**: no gain past the noise on the desk and a loss at dawn; RADV offers none (also `AGENTS.md`).
- **The landing resolved once off whichever images hold its hit**: RADV four registers more, NVIDIA 14–18% slower on
  the mapped contents.
- **The layers' frame made again past the stack in every tuple with maps**: the Repack's bounce +6.6–9.5% on AMD; kept
  only where the scene has a relief.
- **Stores ahead of a traversal that gain no wave**: the eye's hit ahead of its resolve, the eye's ray start made
  again past it, the placement's row read again past the stack, the material's fields grouped by where a hit reads
  them, a relief site's axes made again at the lights, a shadow ray held as a narrow record
  (`docs/research/2026-11-09-passage-record.md`) — each a register or more, or no change.
- **The direct stage handing the bounce its surface**, **the ambient ray as a fourth turn of the direct stage**, a
  surface kept apart for later rays, and every ray of a pixel in one dispatch: each costs the direct stage more than
  the bounce gains, or a landing slot a ray (130 MB at 1080p).
- **The fog's history read ahead of its rays** (`fog2`) and the moon's turn skipped with no moons (`fog4`): the read
  past the rays is the desk's and the AMD iGPU's whole gain.
- **Smaller shared tiles in the clamp by decoding the short history's taps a pixel**: 6 → 8 waves on RADV but the clamp
  +7–13%; **the clamp's means as two reads a tap**: +2.2–2.9%.
- **The water's stage tracing the peel again**: desk +0.7%, handheld water 2.95 against 1.91 ms.
- **The pane filter over the layers' tiles alone**: at most 0.3 ms on the handheld (filter off), and any faded actor
  is a layer.
- **A top level built for a fast build**: RADV builds it the same either way.
- **RADV's wave64 for the ray tracing launches** (`RADV_PERFTEST=rtwave64`): the handheld's dawn air 13.29 → 16.75 ms.
- **A fence per acquire slot in the presenter**: the wait moved into `vkQueuePresentKHR`.
- **One moon ray a froxel where the sun is down**: the moons fall under `FOG_SHAFT_FLOOR` at dawn already.
- **Scene instances made by the cell preloader**: 3 ms off a crossing's worst frame for 650 MiB, where NPCs, which no
  preloaded instance reaches, make the worst (`docs/research/2026-11-09-instance-preloading.md`).
- **Capping the shadow ray's nearest search where the penumbra saturates** (analysis): an open ray then walks two
  traversals, and open sky rays are most of them at noon.
- **The peel's queue in workgroup shared memory**, a lane's slots of `LAYERS_KEPT`: `panes` 17 registers fewer on
  RADV, but 6144 bytes of shared memory cap it at five waves, the handheld's `panes` ran 10.36 ms at the crystal
  against 10.09 under one stack of layers, and the eye's stage frees no register for it and falls from eight or
  nine waves to five (`docs/research/2026-11-30-stage-records-and-stores.md`).
- **The fog's reprojection coordinate made past its rays**: 77 → 79 registers on RADV. **`media`'s eye ask made
  again past its column**: 161 either way, one over the tier's edge.
- **One texture point a ground stack**: a layer's own transform is the row's, held by two tests, and no zone moved
  on the handheld's vanilla places (`docs/research/2026-11-30-stage-records-and-stores.md`).
- **The sprites' emitters as a compute dispatch, a texture's mean a fact of its arrival** (analysis): a lane an
  emitter a frame and sixty-four fetches of a coarsest level, against a count pushed to a dispatch and a new field
  of every texture's record.
- **The fog's small fetches spared** (analysis): `fogintegrate.comp`'s own texel fetched once, a crossing's rows of
  `lib/medium.glsl` read once, an eye's form of `fogEdgeOver`: a fetch the texture cache serves, as the pass's own
  measurement found of its nine columns, loads through read-only references, and three instructions.
- **A ground stack's own sheet's point made again past its layers**, which wears no map of its own sheet's
  (`Rtx::GroundAdopter`): the point is not what rides the layers' loop, `bounce maps relief` 100 → 103 before
  scheduling on RADV and no kernel fewer. **The peel's queue's last slot cleared as a turn takes its nearest**: the
  compiler held it constant already (`docs/research/2026-12-03-resolve-order-registers.md`).
- **The eye's own solid's surface channel left to the direct stage**, a store and a load a pixel fewer: `direct`
  given 112 registers for 96 on RADV on vanilla, at 94 before scheduling for 93
  (`docs/research/2026-12-03-frame-memory-traffic.md`).
- **Declined untried**: `FFX_HALF` in the upscaler (moved a still picture 0.30–0.58 px, `fsrcallbacks.glsl`); `fsr
  accumulate` under 112 registers (AMD's own code, kept as it came); the wavelet's divisions as reciprocals (a few per
  cent of a zone at most, and it rounds otherwise); sorting `SceneDesc::orderLights` (tens of microseconds, and the
  order is the one the frame needs, `docs/research/2026-10-22-light-ordering-share.md`); `[[dont_unroll]]` on the
  clamp's square (the shared memory sets its waves).

## Decisions

- **RADV's ray query records are Mesa's to say dead, and the handheld runs its stock driver**: sixteen lines in
  `lower_rq_initialize` store the two records' remaining fields undefined, which the Vulkan specification makes
  unreadable before a traversal writes them; under the drm-shim `panes` runs five waves for four in three tuples
  and the eye's stage with a relief nine for eight, no kernel more
  (`docs/research/2026-12-03-radv-ray-query-fields.md`, which holds the diff). A proposal for Mesa's tracker.
  Refused: a patched driver staged on the handheld for a frame's figure, a driver build nobody plays under; a
  second query or `rayQueryTerminateEXT` in the modules, neither of which writes the records.

