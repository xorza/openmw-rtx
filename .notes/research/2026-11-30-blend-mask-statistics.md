# Whether a blended texture's alpha says mask or pane — 2026-11-30

Every texture a mesh under an Over blend (`SRC_ALPHA, ONE_MINUS_SRC_ALPHA`, no test of its own) names, whose alpha falls
under solid somewhere, read at its finest level in three profiles: vanilla with both expansions (316 textures, 248 of
them reaching solid), M[FR] (1030, 739) and the PBR stack (294, 229). A texture is counted once a profile, the file the
profile's load order resolves. A mesh's textures are taken whole where any of its alpha properties blends, so a
texture an alpha-tested shape of the same mesh wears is counted too.

Today a texture that reaches solid anywhere is a mask (`Rtx::Material::isSoftEdged`): cut at a half for every light
ray, and met by the eye by its alpha under the cut alone. GitHub #80's crystal, `tx_crystal_03.dds`, has 1.3% of its
texels at 255 and the rest between, so it draws solid wherever its alpha is past a half.

## The share of a texture's cover a cut at a half misstates

`Σ min(a, 1 − a) / Σ a` over its texels, for the textures that reach solid:

| | vanilla | M[FR] | PBR |
|---|---|---|---|
| under 0.02 | 149 | 468 | 155 |
| 0.02 to 0.05 | 31 | 34 | 28 |
| 0.05 to 0.10 | 13 | 29 | 9 |
| 0.10 to 0.15 | 12 | 40 | 4 |
| 0.15 to 0.20 | 9 | 22 | 1 |
| 0.20 to 0.25 | 2 | 11 | 2 |
| 0.25 to 0.30 | 0 | 10 | 3 |
| 0.30 to 0.40 | 6 | 25 | 3 |
| 0.40 to 0.50 | 4 | 17 | 4 |
| 0.50 to 0.70 | 15 | 43 | 15 |
| 0.70 and over | 7 | 40 | 5 |

Vanilla alone parts at 0.25 to 0.30, which holds nothing. M[FR] fills it with blood decals, a Skyrim spider web, the
Hlaalu wall decals and a dragon priest's skin, and 0.20 to 0.25 with the oil crust, a light and filth decals; the PBR
stack's replacer of `tx_bc_moss_03` stands at 0.20 to 0.25 where vanilla's stands at 0.365.

Vanilla's textures #80 names: `tx_crystal_03` 0.732, `tx_webbing00` 0.873, `tx_gg_fence_01` 0.533, `tx_bm_lightbeam`
0.454, `tx_egg_kwama01alpha` 0.418, `tx_bc_moss_03` 0.365, and `tx_bm_icelayer_01` 0.158, among the leaves: its alpha
is partial at 88.5% of its texels and its mean 0.86, an ice nearly opaque everywhere. Leaves and banners: `tx_leaves_02`
0.054, `tx_bc_leaves_02` 0.136, `tx_banner_temple_01` 0.006. Every vanilla mesh that wears `tx_gg_fence_01` — Ghostgate's
`ex_gg_fence_s_*` and the force fields of Mournhold and Solstheim — gives its material an alpha of 0.5 or 0.2, so it
was a pane before any reading of its texture.

## The same, off the fringe

The misstated share carried by partial texels (alpha 0.1 to 0.9) with no texel of 0.9 and over and no texel of 0.1 and
under both within two texels, a mask's soft edge being the band between its paint and its holes; the three profiles
together:

| | textures |
|---|---|
| under 0.01 | 822 |
| 0.01 to 0.02 | 85 |
| 0.02 to 0.05 | 30 |
| 0.05 to 0.10 | 46 |
| 0.10 to 0.15 | 29 |
| 0.15 to 0.20 | 11 |
| 0.20 to 0.30 | 39 |
| 0.30 to 0.50 | 58 |
| 0.50 and over | 96 |

No gap either: frescos, blood decals and wall decals fill 0.05 to 0.20.

## What RTX Remix does

Read from `dxvk-remix`'s main branch: no option or code reads a texture's alpha to decide its kind. A legacy blended
surface resolves a texel at a time (`resolve.slangh`): skipped at or under `resolveTransparencyThreshold` (1/255), a
hit at or over `resolveOpaquenessThreshold` (254/255), and between, on primary rays with `enableStochasticAlphaBlend`,
skipped or met by chance. What a texture is otherwise is the user's tag lists (`rtx.hairCardTextures` renders a blend
as a cutout, `rtx.particleTextures`, `rtx.decalTextures`, `rtx.ignoreAlphaOnTextures`).

## What a threshold of 0.28 turns from mask to pane, shape by shape

A shape changes where its nearest alpha property blends `SRC_ALPHA, ONE_MINUS_SRC_ALPHA`, its nearest material's
alpha is one (under one it was a pane already), it is triangles and not particles (which are emitters and read no
material kind), and its base texture reaches solid at a misstated share of 0.28 or more. Every mesh was read, block by
block; M[FR] left 16 of its 49,725 files unread.

- **Vanilla, 10 textures**: `tx_webbing10` 0.918 (104 placements), `tx_webbing00` 0.873 (52), `tx_crystal_03` 0.732
  (166), the illusion and frost spells' `vfx_flare02` 0.690 and `vfx_blueglow` 0.689, the Sixth House chalk drawings
  `tx_dagoth_chalk10` 0.612, `30` 0.366 and `00` 0.349 (14 placements in Kogoruhn and Morvayn Manor), the fires' ash
  `tx_fireash00` 0.596 (297), and `tx_bc_moss_03` 0.365 (451). `tx_egg_kwama01alpha` and `tx_bm_lightbeam` add
  (`SRC_ALPHA, ONE`), so the statistic never reads them; Ghostgate's fence and the force fields are panes by their
  materials' alpha.
- **The PBR stack, 8**: vanilla's less `tx_webbing10` and the moss, whose replacers stand under the threshold, and with
  `tx_ashl_banner_03` 0.286.
- **M[FR], 104**: some 25 bound weapons' blades and grips, waterfalls, blood decals and Tamriel Rebuilt's Dunmer wall
  decals (0.288, on 24 meshes), frescos, windows and glass, glow bugs, a sky sphere, a creature's fur, and one grass,
  `wg_grs5_3` 0.294.

Shot with every blend read as a mask and again at 0.28: a chalk drawing in Kogoruhn's Vault of Aerode turned from the
wall's warm brown (14, 8, 3 in display values) to a neutral grey (20, 19, 18), a pane being lit as a path's end
(`paneAnswerOf`) where the wall it is drawn on takes the traced bounce; the moss in Molag Mar's Underworks thinned to
the soft strands the rasterizer blends; the ash over a fire in the Cave of Hidden Music did not move.

## How far a layer stands off what is behind it

Each layer pixel painted by the gap between the layer and the solid the eye's ray met next, along the solid's normal,
and by the cosine between their planes, read off shots in bands:

- **Vanilla's chalk drawings in Kogoruhn's Vault of Aerode**: on the walls under a unit, on the floor one to one and a
  half; their planes within a cosine of 0.999 of their walls' and floors'.
- **Tamriel Rebuilt's Dunmer wall decals under M[FR]**: in Narsis's Council Quarter sewers under a unit; on Narsis's
  facades from under one to four, and a few sixteen and more; within 0.99.
- **Free-standing layers**: the Underworks' moss, the Sarys and Falasmaryon webs, Dubdilla's and Mount Kand's crystal,
  sixteen and more off what is behind them but in a strip where they meet it.
