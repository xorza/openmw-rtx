# Open issues

- **The handheld's PBR tour outruns 18 cells**: `tour --every=1 --expected=pbr` at `0b78a2c8a4` (rtx-v26.11.9) on the
  handheld reports 18 `outrun` faults, cells that never stood whole while the player was in their column: 12 first at
  leg 11 (`land--26,15`, frame 1963) and 6 at leg 12 (`land-15,18`, frame 2004). The desk's PBR tour at the same
  commit has none. Legs 1-12 flown with `--every=1` twice at 26.11.9 and twice at 26.11.7: 9 outruns at leg 3 in one
  26.11.9 flight, none in the other three. Over legs 2-12 of every flight at either commit the content holds its cap
  (5088 MiB), 333-376 drains are given up and 174-203 meshes go missing, and the placing hand-over waits out its 10 s
  on some legs.

- **A blend whose texture is translucent nearly everywhere is traced as a mask when a few texels reach solid**
  (GitHub #80): `tx_crystal_03.dds` (`in_t_crystal_01`, `in_icesheet_01`) has 1.3% of its texels at 255 and 98.7% of
  its painted texels between, and draws as a solid crystal with dithered holes where `objects.frag` blends it. Among
  vanilla's Over-blended textures that reach solid, the same holds for `tx_gg_fence_01` (the force fields),
  `tx_webbing00`, `tx_bc_moss_03`, `tx_bm_icelayer_01`, `tx_bm_lightbeam` and `tx_egg_kwama01alpha`.
- **A glow's shown brightness follows the exposure, where the rasterizer's is fixed to the display's white**
  (GitHub #80): a campfire's additive flame reads dim at noon, and a Bitter Coast mushroom's cap (emissive 0.5) reads
  blown out at night, where `objects.frag` clamps the lighting it sits in to one at every hour.
- **A BC7 `.dds` file is refused**: OpenSceneGraph's DDS reader loads a DX10 file of BC7 as
  `GL_COMPRESSED_RGBA_BPTC_UNORM` or `GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM`, which `readFormat`
  (`components/rtx/image/textureformat.cpp`) lists no row for, so the texture is `Unnamed` and `checkFormat` refuses it
  as a format "this renderer does not upload". The rasterizer draws the same file. `TextureFormat::Bc7Srgb`'s comment
  says no reader names BC7.
- **OpenSceneGraph's DDS reader refuses a DX10 file of BC1, BC2, BC3, `BC7_TYPELESS` or eight-bit RGBA or BGRA**
  (DXGI 27-29, 70-78, 87-88, 90-93, 97; OpenMW/osg at `e568aace`, `ReaderWriterDDS.cpp`): its DX10 switch has no case for
  them and returns no image, so both renderers draw the warning texture for such a file.
