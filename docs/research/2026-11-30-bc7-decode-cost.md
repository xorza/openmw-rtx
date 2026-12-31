# What decoding a BC7 file's blocks costs — 2026-11-30

What the host pays to read a BC7 file's texels through its readers (`Pixels::decodeBc7`), against the BC3 block it reads
today and the BC7 encoding it already pays for a file's coarser levels.

## Measured

Over 65 536 blocks of a synthetic 1024-square picture, one core of a high-end laptop CPU, the vendored sources built
standalone at `-O3 -march=x86-64-v2` (not the tree's profile):

| | a block |
|---|---|
| `bc7decomp::unpack_bc7` | 39.6 ns |
| `rgbcx::unpack_bc3` | 16.7 ns |
| bc7enc's default search | 3.6 µs |

## What it comes to

A 2048-square level is 262 144 blocks, 10 ms of decoding on one core. A file's facts walk its finest up to four times
and a chain build twice, so at most some 60 ms once a file a store, beside some 300 ms of BC7 encoding for the same
file's coarser levels.

## Content

No loose `.dds` of the three profiles on the desk is BC7 or carries a DX10 header at all: 46 305 scanned, DXT1, DXT3,
DXT5, ATI2 and uncompressed; archives not scanned. Tamrielic PBR's West Gash (4K), a replacer, ships 34 of its 42
textures as DX10 `DXGI_FORMAT_BC7_UNORM` (98), 4096-square with their chains, 22 369 796 bytes each.
