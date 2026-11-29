# Proposal: a BC7 file read as it is

A `.dds` in BC7 is refused today: OpenSceneGraph's reader loads a DX10 file of `DXGI_FORMAT_BC7_UNORM` (98) as
`GL_COMPRESSED_RGBA_BPTC_UNORM` and of `_SRGB` (99) as `GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM`, TOP_LEFT and unflipped
(OpenMW/osg at the port's `e568aace`, `ReaderWriterDDS.cpp`), and `readFormat` names neither, so the slot is `Unnamed`
and `checkFormat` refuses it. The rasterizer draws the same file. The device side is ready: `Bc7Srgb`/`Bc7Unorm` map
to `VK_FORMAT_BC7_*_BLOCK`, and every uploadable format is already a device requirement. What is missing is the name
and every host reader of a file's texels, which know BC1 to BC5 and loose bytes alone.

No loose `.dds` of the three profiles is BC7 or carries a DX10 header at all (all 46 305 scanned: DXT1, DXT3, DXT5,
ATI2, uncompressed; archives not scanned), so the change moves no picture of theirs; it is for a replacer that ships
BC7.

## Decisions

- **Both BPTC spellings name BC7, and the slot decides the encoding**: `Bc7Srgb` in a colour slot, `Bc7Unorm` in a
  data slot, whichever the file states, as `readFormat` already reads BC1 to BC3 ("one format for both spellings").
  Refused: the file's `_SRGB` flag deciding, which would read a colour written as `BC7_UNORM` as data, brighter
  than painted, where the rasterizer draws it as painted; it is the slot that knows what the bytes are.
- **The host reads a BC7 block whole, through the readers that know every format** (`ChainBuild::build`, "the
  readers that know every format"): `walkBand`, `texelAt` and `AlphaImage` decode the block into its sixteen texels
  and read them as a loose row of four is read. `FormatTraits::mColour` becomes a sum type, `ColourRead { None,
  Texel, Palette, Block }`, since a blocked format now reads one of two ways (BC1 to BC3 their four-colour palette,
  BC7 the whole block). The decoder is bc7decomp, vendored in `extern/rgbcx` beside the encoder and the tests'
  reference decoder already: no dependency added. Exact: BC7 decoding is integer and bit-exact by its spec, and a
  block of the reserved mode decodes to transparent black, as the spec and DirectXTex (`D3DX_BC7::Decode`) state and
  bc7decomp does. Cost: 40 ns a block, 10 ms a walk of a 2048-square level on one core, against 17 ns for BC3
  (measured below); a file's facts walk its finest up to four times and a chain build twice, so at most 60 ms once
  a file a store, beside some 300 ms of BC7 encoding for the same file's coarser levels.
  Refused: the finest decoded once into an RGBA8 buffer the readers read as loose, a second route beside the
  readers, with a finest-sized buffer and its scratch prediction at three sites (the facts, the chain build, the
  conversion's specular) to save some 40 ms a 2048-square file once a store.
- **A BC7 file's chain keeps its finest as the file holds it** (`ChainForm::Own`), wherever a block file's chain would
  be made whole in BC7 (a chainless file up to `sLargestBc7ChainSide`), its coarser levels encoded by bc7enc as
  "A coarser level is encoded on the host in the file's format" says. A BC7 normal map alone is made whole, since its
  finest is laid again as unit normals ("A normal map is whole in BC7, in one encoding"). Refused: the finest encoded
  again, a second generation of BC7's loss for a block that is BC7 already.
- **One rule picks a chain's form** (`ChainPass::formOf`, of the file's format, encoding, whether it is chainless and
  small, and whether it holds a cut), read by `ChainPass::run` and by `shapeOfFile`, which states the same rule again
  today ("the form `ChainPass::run` takes, but for a cut") and would have to learn the BC7 arm twice. `shapeOfFile`
  hands it no cut, as it reads none now. Every other format's form is unchanged.
- **BC6H stays refused, unnamed**, by the user's decision: no content of the three profiles has one, and no slot of
  this renderer gives an HDR float file a meaning. Refused: named and refused, a third kind of arrival for one name;
  read, a new dependency (bcdec) and a meaning to choose for floats past one in a colour slot.
- **The facts' version moves, and the file key's does not**: `FileFactsPass::sVersion` 2 → 3. A source index record
  (`sourceindex.cpp`) is trusted by the file's stamp and holds the key and the facts derived when the file was
  refused: a BC7 file's old key and default facts (opaque, a mean of nought) would stand until its stamp moved, which
  is quietly wrong. The version is in the records' signature, so every record goes and every texture is read once
  more at the next loading screen; no chain is made again, since only a BC7 file's key moves (`hashFile` now
  describes it). Refused: `sFileKeyVersion`, which keys every file anew and makes every chain of every profile again;
  no bump, the quiet wrong above.

## Where it lands

- `image/textureformat` — two `sGlFormats` rows; the BC7 rows' comment ("never a file's") and `mColour` →
  `ColourRead`; `isBc7` beside `isBc1`.
- `image/blockdecode` — `decodeBc7(std::span<const std::byte, 16>, std::span<std::uint8_t, 64>)`, the one BC7 decoder,
  and its case in `decodeBlocks`, which the GUI's `SlotTexture` reads (a BC7 interface image falls to `getColor` today,
  with the warning that it may show wrong).
- `image/texels` — `walkBand` and `texelAt` switch on `ColourRead`, the `Block` arm a decoded block's rows.
- `image/alphaimage` — `decodeBlock` takes the whole block (its first eight bytes today) and decodes BC7's alpha; its
  `default: into.fill(255)`, which answers opaque for any block format it does not know, becomes BC4 and BC5 stated
  opaque and every other format a broken contract, as `toVulkanFormat` lists its never-uploaded formats.
- `image/chainbuild` — `rebuilds` takes BC7; `encode` in a BC7 file's own format goes through `encodeLevelsBc7` from
  level `from`, and its hand-counted `isBc1 ? 8 : 16` block size becomes `layoutOf`.
- `preprocess/texture/chainpass`, `preprocess/texturehands` — `formOf` and its two readers.
- `preprocess/texture/filefactspass` — the version.
- `extern/rgbcx/CMakeLists.txt` — its comment says bc7decomp is the tests' and the benchmark's alone.
- `docs/architecture.md`, "The content store" — the first and third decisions, on landing; the measurement to
  `docs/research/`.

`ConversionPass` needs nothing of its own: a BC7 diffuse's base colour is `Own` through `encode`, and a BC7 `_spec`
reads through the readers. Nothing here is upstream's code.

## Tests

Extended where a fixture stands, each value worked by hand:

- `RtxTextureFormatTest.everySpellingReadsAsItsFormatAndNamesItself` — the two BPTC spellings in both encodings; the
  loop of "formats no spelling reads" goes, and each case states its `ColourRead`.
- `RtxBlockDecodeTest.eachBlockReadsAsTheTexelsItHolds` — a mode 6 block (RGBA endpoints with their p-bits, indices 0,
  8 and 15 to the weights 0, 34 and 64 of 64), a mode 5 block (its alpha apart, a rotation), and the reserved mode
  as transparent black.
- `RtxAlphaImageTest` — BC7's alpha beside BC2's and BC3's; `aBlockFormatReachesSolidByItsBlocksAndNeverByItsPadding`
  and `alphaRange` swept over BC7; the scratch test's no-allocation reading of a BC7 image.
- `RtxTexelTest.aBandIsEveryTexelTexelAtReadsInRowOrder` — BC7 in its sweep; `RtxMeanTexelTest` a BC7 sheet's mean.
- `RtxChainBuildTest.aBlockCompressedChainIsEncodedInTheFilesOwnFormat` — a BC7 file, its levels from 1 the blocks
  `encodeBc7` makes of the same build.
- New, `RtxChainPassTest`: `formOf` swept over format × encoding × chainless × small × cut against today's forms, BC7's
  arms added; and a chainless BC7 colour whose made chain's first level is the file's bytes.
- New: a DX10 BC7 file (`ddsfile.hpp` gains its writer) through the real reader, both DXGI spellings, described with
  its levels counted as OpenSceneGraph counts them.
- `RtxPassVersionsTest` — a BC7 sheet's facts recorded under version 3.

## Verifying

- `./omw shot --views=all --map --upscaler=off` before and after on vanilla: no picture moves.
- A temporary profile layering BC7 re-encodings (both DXGI spellings, made by bc7enc) of the textures at one view
  over vanilla: its shot against vanilla's differs by the encoding's error alone, and the report names no refusal.
- `./omw gate` at the end.

## Measured

`unpack_bc7` 39.6 ns a block, `rgbcx::unpack_bc3` 16.7 ns, bc7enc's default search 3.6 µs, over 65 536 blocks of a
synthetic 1024-square picture, one core of a high-end laptop CPU, the vendored sources built standalone at `-O3
-march=x86-64-v2` (not the tree's profile).

## Out of scope

- OpenSceneGraph's reader refuses a DX10 file of BC1 to BC3, `BC7_TYPELESS` or 8-bit RGBA, in both renderers
  (`.notes/ISSUES.md`).
