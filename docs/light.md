# The light

What a surface is made of, how its light is traced and filtered, and what the shaders are held to.

*(user)* marks a decision the user made.

## Materials

- **The surface is glTF 2.0's metal-roughness** (`shaders/brdf.h`); a vanilla surface is that model with no specular
  reflectance.
- **A vanilla colour reaches the trace as it was painted** *(user)*, as RTX Remix draws it. Refused: dividing out an
  estimate of the painted light, which took out the grime with it.
- **A model's vertex colour tints by its hue and a share of its brightness** *(user)* (`VERTEX_COLOUR_SHARE`), as RTX
  Remix's `rtx.vertexColorStrength`. Refused: the hue alone, which drops the grime; the colour whole, which darkens a
  corner twice.
- **A blend is a pane where a cut misstates much of its texture** *(user)*: otherwise a mask cut at a half (GitHub #80).
  Refused: a texture reaching solid anywhere as a mask; every texel of a mask met by its alpha, whose noise the user
  refused; a list of textures (`.notes/research/2026-11-30-blend-mask-statistics.md`).
- **A layer that lies on the solid behind it is that solid's paint** *(user)* (`liesOn`), as RTX Remix blends a decal
  onto its surface. Refused: every layer lit by a bounce of its own
  (`.notes/research/2026-11-30-panes-and-paint-bench.md`).
- **A mapped normal's light fades by GGX's shadowing**, as Cycles (Conty Estevez et al. 2019). Refused: Chiang et al.
  2019, flat patches at a grazing sun (`.notes/research/2026-11-07-bump-terminator.md`).
- **The normals the content smoothed across a hard edge are split, each face taken as it is wound** (`CreaseSplit`,
  GitHub #83). Refused: a face turned to the side its authored normal stood on, which lit Vivec's entrances from behind.
- **A shadow ray leaves from the surface the vertex normals describe only toward the facet's terminator**, as Cycles
  weighs Hanika's offset. Refused: the lift on every ray, which took the sun past a ledge
  (`.notes/research/2026-11-19-shadow-lift-leak.md`).
- **A `_spec` map's blue is an occlusion on indirect light alone**, as Filament and Unity's HDRP read one. Refused: in
  the albedo, which darkens the sun (`.notes/research/2026-11-07-specular-map-blue-channel.md`,
  `.notes/research/2026-11-28-specular-occlusion.md`).
- **One specular layout, a classic map converted** *(user)*, as Khronos converts specular-glossiness. Refused: the
  layout as a setting; every map read as metal-roughness.
- **An `_nh` map's relief is marched, as RTX Remix marches it** (Tatarchuk 2006), once by the trace and read back by
  every later stage. Refused: a max-mip quadtree; true displacement
  (`.notes/research/2026-11-08-parallax-occlusion-techniques.md`, `.notes/research/2026-11-08-height-map-range.md`,
  `.notes/research/2026-11-08-relief-cost-and-noise.md`).
- **A relief is marched in the frame of the sheet its texture is laid on** (`ReliefFrame`). Refused: the mesh's
  tangents, whose relief swam under a temporal upscaler (`.notes/research/2026-11-21-relief-frame-swim.md`).
- **A mod's detail, decal, bump and gloss maps are read as `objects.frag` reads them**, behind a material's bit
  (`MATERIAL_MOD_MAPS`, `.notes/research/2026-11-15-mod-maps-registers.md`).
- **A back face's normal is turned round, and groundcover's mirrored through the card** (`MATERIAL_GROUNDCOVER`).
  Refused: mirroring every surface's, which facets a smooth surface seen from its back.

## Reconstruction

- **`RenderProfile` is what a run decides once, and `Reconstruction::resolve` the one rule** for who filters the light,
  the jitter, the noise source and the texture level bias.
- **Who filters the light follows what the upscaler takes**, a capability and never a vendor
  (`.notes/research/2026-11-11-ray-reconstruction-against-super-resolution.md`).

## The eye and the upscalers

- **The sprite list has room for the sprites no report has counted** *(user)* (`SpriteListSize`), since a cell arrives
  with its emitters in one frame (`.notes/research/2026-12-05-the-sprite-list-outgrown-at-a-cells-arrival.md`). Refused:
  the share for every sprite on every frame; the list held at its cap, as Nanite's fixed budget.
- **A frame with no past is shown at what it meters** *(user)* (`MeasuredExposure`), Unity HDRP's rule at a history
  reset; that frame is traced and not shown (GitHub #86, #87). Refused: a bright day's exposure to open from; a start by
  the hour and the place, a guess (`.notes/research/2026-12-02-the-eye-at-a-cut.md`).
- **What the eye sees of a glow, a sheet and an additive blend is shown at one value whatever the exposure** *(user)*
  (`SHOWN_WHITE`, GitHub #80), as Unity HDRP's emission at an exposure weight of nought. Refused: a weight between
  nought and one, a number chosen by eye.
- **A lamp's own model is lit at the flame's scale near the flame and at the room's away from it** (`lampHeld`,
  GitHub #123), by the share of its view the flame fills. Refused: the flame's scale over the whole model, which
  darkened a candle's dish on a lit table; the model left out of its lamp's light, which leaves the wax dark.
- **Night-Eye's lift is light the composite adds before the upscaler, at the glow's white** *(user)* (`liftLightOf`,
  GitHub #106), and the meter takes it back so no exposure adapts it away. Refused: the lift laid over the picture after
  the curve, which showed the upscaler's jitter; vanilla's lift kept exact on a dark surface; its reads skipped while
  Night-Eye is off *(user)* (`.notes/research/2026-12-15-night-eye-lift-and-the-upscaler.md`).
- **The lift crosses the stages in integer words of its own.** Refused: the final channel used again, which moved pixels
  with Night-Eye on; a wider slot through the layers, for next to no gain
  (`.notes/research/2026-12-29-two-image-hit.md`).
- **`Upscaler` is FSR's passes from AMD's headers or DLSS Ray Reconstruction** through the driver's NGX and the player's
  library; a `dlss` refused fails the start. Refused: an `auto` that falls back.
- **FSR accumulates in groups of 16×8 pixels**, each Lanczos weight worked out once across a group
  (`.notes/research/2026-12-29-fsr-accumulation.md`). Refused: the colours cached in shared memory, dearer on the
  handheld; its lock history and its display output in one image, which feeds the next frame the sprite pass's edits.
- **DLSS means Ray Reconstruction** (`.notes/research/2026-11-11-ray-reconstruction-against-super-resolution.md`).
  Refused for it: water left unblended or split at random, and the demodulated channels dropped. Not handed to it, and
  not measured: a specular hit distance, and the colour before transparency.
- **What NGX allocates is frame memory the reserve counts**, measured off NGX's stats.

## The bounce

- **One bounce, no deeper path** *(user)*, and **every eye hit traces its bounce**
  (`.notes/research/2026-11-05-room-ambient.md`, `.notes/research/2026-10-03-bounce-rate.md`); a room's record is not
  its light where one is traced *(user)*.
- **No reuse of the bounce**: ReSTIR GI's gained nothing once the denoiser kept a rare bright sample's light, and added
  bias.
- **Several bounce rays a pixel, averaged** (`[RTX] bounce rays`), as NVIDIA's NRD sample
  (`.notes/research/2026-11-01-bounce-rays.md`).
- **Indirect lighting can be turned off** (`[RTX] indirect lighting`): a kernel apart (`unbounced.comp`) stands the
  ambient under one occlusion ray.
- **A bounce's landing reads no normal map and takes its lobe as diffuse** (`lobeAsDiffuse`), as Unreal's surface cache.
  Refused: the lobe dropped, a metal black in the bounce (`.notes/research/2026-11-19-one-kernel-registers.md`).
- **A landing's diffuse half keeps what its lobe did not reflect** *(user)*, as Fdez-Agüera splits a surface's response
  (JCGT 8(1), 2019). Refused: the sum, which returns more than it met
  (`.notes/research/2026-12-01-shading-once-a-surface.md`).
- **A draw's azimuth goes through `phasorAt`**: Vulkan bounds `sin` and `cos` inside `[-π, π]` alone.
- **A frame's rays take the next steps of the golden-ratio turn** (Wolfe et al. 2022). Refused: a hash a ray.

## The denoiser

`denoise/` runs where the renderer filters the frame, each history held to the frame before's surfaces.

- **The filters are the field's**: for the bounce's diffuse light ReLAX's fast-history clamp, Zeng et al.'s disoccluder
  history, NRD's history fix and SVGF's wavelet; for the shadows FidelityFX's Shadow Denoiser; for the glossy light and
  the layers a temporal filter holding a slow mean.
- **Where a lamp moved, came or went, the bounce's history is dropped by how much of the lamp's light changed there**,
  A-SVGF's antilag with a gradient the host knows exactly. Refused: the clamp alone; gradients re-shaded from samples.
- **A rare bright bounce is held to a ceiling of the frame's white and the rest dropped**, as Lumen's `MaxRayIntensity`.
  Refused: ReBLUR's ring on every history, which doubled the bias
  (`.notes/research/2026-11-13-a-bright-emitter-in-the-mages-guild.md`).
- **A frame with a sea composes in the cascade, and its split pixels are blended after it** *(user)* (`SplitBlendPass`),
  as Quake II RTX interleaves its fields. Refused: the composite pass on every frame of a cell with water
  (`.notes/research/2026-12-01-air-readers-and-split-blend.md`).
- **The glossy and the pane histories span half a second and at most 32 frames** *(user)* (`LAYER_HISTORY_SECONDS`), as
  NRD sizes a history from seconds. Refused: 32 frames at any rate, a long trail on the handheld
  (`.notes/research/2026-12-01-history-gathers.md`).
- **A temporal filter matches its history's taps first and gathers them after.** Refused: one loop that matches and
  sums, a tier of registers on AMD's drivers.
- **A pass declares no shared tile it does not read** (`.notes/research/2026-11-13-amd-integrated-register-tiers.md`).
- **The denoised frame is not bit-exact on every card**: under a busy queue the first wavelet dispatch after a pipeline
  drain sometimes differs by a half-float step at a few texels. Everything before the wavelet stays exact, and
  `FrameHashes` and `shot` allow for it.

## The shaders

The trace is compute stages in one fixed order (`sStages`): `visibility` peels the eye's rays to a pixel's surface,
`water` walks the sea, `paint` resolves the layer a solid wears as its paint, `direct` and `lamp lists` add the direct
light, `media` the shafts, `panes` the layers, `bounce` and `landing` the bounce (or `unbounced` in their place), then
the composite. Every ray is a ray query.

- **Every stage is a compute dispatch on every device**: AMD's Windows driver drew a ray generation stage wrong
  (`.notes/research/2026-10-19-amd-windows-driver-faults.md`). The fog's two ray passes are dispatches as well, a third
  shorter on RADV (`.notes/research/2026-12-29-gpu-pipeline.md`); the sprites' traces stay launches, no faster as
  dispatches.
- **A stage a kernel, in one fixed order**, the channels between them, as Quake II RTX traces its stages: one kernel
  carrying every walk's record spilled (`.notes/research/2026-10-21-amd-integrated-stage-times.md`). Refused: a
  wavefront with queues; every point's light stored.
- **No kernel spills past its ceiling, in any tuple** (`RtxVisibilityKernelsTest`): each driver's ceilings only fall
  (`.notes/research/2026-10-22-amd-integrated-spill-ceilings.md`). Refused: a recorded figure a kernel and tuple, which
  goes stale.
- **Every pipeline captures its statistics**, the game's too, so a player's log names a kernel that spills
  (`.notes/research/2026-11-13-pipeline-statistics-cost.md`).
- **Few places a module starts a ray query** (`queryScene`), held by a test: AMD's Windows compiler writes a whole
  traversal at each (`.notes/research/2026-10-19-amd-windows-trace-compile-memory.md`). A committed triangle's corners
  are read off the scene's vertices, since that driver fetches them wrong.
- **A stage's phases are loops of their own**, so only one walk's records stay live across a traversal
  (`.notes/research/2026-10-30-amd-handheld-stage-times.md`). Refused: `media`'s two marches as one loop
  (`.notes/research/2026-12-01-media-water-sprites.md`).
- **A ray is asked at its turn, and what a traversal does not read is not held through it**: a stage's registers are its
  waves (`.notes/research/2026-11-15-radv-wave-tiers.md`, `.notes/research/2026-11-15-fog-scatter-turns.md`).
- **A stage whose rays wait on no other's answer works out its light before the first one**, as NVIDIA's best practices
  ask (`.notes/research/2026-11-30-stage-records-and-stores.md`).
- **`resolve` is one function, its phases in the order the registers were measured to allow.**
- **The surface a pixel is the hit the trace stored**, resolved again by later stages, as Falcor's visibility buffer
  (`.notes/research/2026-11-19-one-kernel-registers.md`): the triangle, its barycentrics and one texel of the ray
  (`.notes/research/2026-12-29-two-image-hit.md`). Refused: tracing the eye's ray again; the resolved surface stored,
  nearly twice the bytes; a third image for the solid alone, sixteen bytes a pixel more; a shading stage of its own.
- **A landing carries its draw in two high bits of its row**, as [FidelityFX SSSR's ray
  lists](https://github.com/GPUOpen-Effects/FidelityFX-SSSR/blob/master/sample/src/Shaders/Common.hlsl)
  (`.notes/research/2026-12-29-stage-traffic.md`). Refused: a weight a tile, which still writes the plain samples of a
  mixed one; a kernel for landings with no maps, dearer on NVIDIA; the gather's draw off the same list, which gained
  next to nothing.
- **The ranks of two consecutive draws share a word** (`.notes/research/2026-12-29-blue-noise.md`). Refused: floats in
  planes of their own, a table twice as large.
- **A path's end asks its turns in one order**. Refused: a list a lane of the turns still owed, faster on NVIDIA and
  dearer on AMD's Windows driver; a subgroup's union of them, dearer on RADV
  (`.notes/research/2026-12-29-two-image-hit.md`).
- **The eye peels `PEEL_DEPTH` layers** *(user)*, the first `PEEL_LAYERS` lit by rays of their own and the rest out of
  the froxels they stand in, as RTX Remix resolves 32 surfaces along a primary ray (GitHub #80). A pane by its material
  is lit by rays only as one of the first `PANE_RAY_LAYERS` *(user)*
  (`.notes/research/2026-11-30-panes-and-paint-bench.md`). Refused: a deeper budget lit by rays.
- **One traversal of the eye's peel keeps the `LAYERS_KEPT` nearest layers it meets**, Gribble et al.'s multi-hit
  traversal (JCGT 2014).
- **No geometry allows a duplicate any-hit**, so a see-through surface counts once; allowing them traversed no faster
  (`.notes/research/2026-10-22-no-duplicate-any-hit.md`).
- **One stack of layers for both eyes** (`PaneStack`), since `over` is associative
  (`.notes/research/2026-11-30-stage-records-and-stores.md`).
- **A see-through hit's coverage is the diffuse's alpha alone**: the dark map's read held registers in every stage that
  walks past a pane.
- **A layer under the water takes its column's shafts from `media`**, as Frostbite's volumetrics light transparents
  (Hillaire 2015). Refused: a march a layer, which spilled (`.notes/research/2026-11-12-panes-column-ratio.md`).
- **The landing and the sea's walk are stages of their own over the pixels and tiles that need them**
  (`.notes/research/2026-10-21-nvidia-stage-costs.md`, `.notes/research/2026-11-02-water-stage.md`,
  `.notes/research/2026-11-09-walks-resolve-once.md`).
- **Every water pixel splits on two checkerboard fields**, one the mirror and one the bed, as Quake II RTX's
  `reflect_refract.rgen`.
- **The frame stored as two dense half-images** where the denoiser reads (`shaders/shared/fields.h`), and a pixel whose
  surface is one in both reads across them.
- **Work only where there is some**: `media` and `panes` dispatch indirectly over the tiles `visibility` lists,
  FidelityFX's classify and compact.
- **A kernel a class of tile, not a frame**: each tile is listed under the most its solids ask (neither maps nor a
  relief, the maps, a relief), as Uncharted 4's deferred pass runs a permutation a tile (El Garawany 2016). Refused: a
  branch on the material in one kernel, which holds the maps' registers on every tile.
- **Specialization constants, not branches, remove what a frame or a tile cannot use** (`lib/variants.glsl`), only where
  the code they remove holds registers: the sea for the frame, the maps and a relief for a class of tile
  (`.notes/research/2026-11-20-sea-kernels-cost.md`). The sun, the moons and a mod's maps are runtime tests.
- **Every driver draws its first frames on the full kernels**; the frame's own tuple compiles behind them and takes
  over, as Godot's ubershaders and Dolphin's hybrid mode. Refused: every tuple ahead of the first frame, minutes and
  gigabytes at a first start. A stage's tuples that its module reads alike are one kernel (`TraceKernels`).
- **Stages that share a zone open it once** (`recordStages`). Refused: a zone a stage, which splits the `direct` row
  kept records compare.
- **A frame's air is traced for its readers** (`VisibilityConstants::mAir`). Refused *(user)*: a froxel's rays gated by
  what reads that froxel; the froxels past every surface left untraced.
- **The lamps light the air by the fog's phase**
  (`.notes/research/2026-11-14-lamp-phase-falling-shade-lanczos-table.md`), **and the eye and a puff each draw a lamp of
  their own in it**, the eye's by the light turned toward it, and a froxel keeps its own share (`lampsInAir`,
  `.notes/research/2026-11-28-fog-lamp-seeing.md`). Refused: one draw for both, and the share averaged over neighbours,
  each of which lit a halo through a wall.
- **A chain under a written image is one dispatch**: AMD's single-pass downsampler, its lanes sharing through shared
  memory alone. Refused: a blit a level, whose drains raised the p99; the downsampler's quad swaps, which Vulkan does
  not promise (`.notes/research/2026-11-13-mip-chains-in-one-pass.md`,
  `.notes/research/2026-12-03-downsampler-shared-memory.md`).
- **Exact numbers over smaller ones**: no f16 arithmetic, no snorm16 normals; a surface's normal is a code of two
  twelve-bit fields (`packSurfaceNormal`), exact as a float.
- **A vertex's normal is decoded by a select and not a branch**: the registers it costs AMD's Windows driver are the
  smaller loss (`.notes/research/2026-11-09-normal-decode-branch.md`).
- **No reuse of direct light**: only the held lamps' visibility is noisy, which the shadow denoiser filters.
- **The lamps' draw is two strata, their visibility one fraction**: the lamps the tile's rays reached most the frame
  before and the rest, as Unreal's MegaLights guides its samples, weighed by Heitz et al. 2018's ratio estimator.
  Refused: a bit field a stratum; ReSTIR's reuse with visibility (`.notes/research/2026-11-13-lamp-strata.md`).
- **A held lamp's ray counts by its share of the light over its odds** (`HeldLamps::mWeight`), so a draw's share may
  stand below nought (`packLampedShare`).
- **8x4 invocations at 32 lanes**, AMD's advice for ray queries on RDNA.
- **Every store of an image or float goes through the census** (`lib/census.glsl`): the harness's modules count each NaN
  or infinity, which `check` asserts away; the game's modules carry none.
