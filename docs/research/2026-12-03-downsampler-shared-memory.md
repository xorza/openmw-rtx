# The downsampler's lanes through shared memory alone — 2026-12-03

AMD's single-pass downsampler (`extern/fidelityfx/gpu/spd/ffx_spd.h`, v1.1.4) shares texels between a workgroup's
lanes two ways: quad swaps with shared memory behind them, its default, and shared memory alone
(`FFX_SPD_NO_WAVE_OPERATIONS`, the SDK's `FFX_SPD_OPTION_WAVE_INTEROP_LDS`). `mipchain.comp` and the upscaler's two
pyramids compiled the default. Master `0b2d797381`.

## What the default leans on

- **A store with no barrier before it.** `check --validation=gpu` stops at `mipchain.comp` on
  `SharedMemoryDataRace-RaceOnStore`: in `SpdDownsampleMip_2` a quad's first lane stores its mean into the shared
  tile at `(x + (y / 2) % 2, y)`, the texel its neighbour loaded on odd rows of quads, and no `barrier()` stands
  between the load and the store. The stored value is the quad's swap of that load, so the load comes first on a
  card whose lanes step together; the layer counts `barrier()` alone as an order, and Vulkan states none here.
- **A workgroup's lanes four by four.** The swaps take local invocations `4k` to `4k + 3` for one quad. Vulkan's
  quads are adjacent subgroup invocations, and nothing in the specification's text on quads read for this note
  ties a compute lane's local index to its subgroup index.
- The layer aborts the run at its first error, so `check --validation=gpu` asserted nothing past the first chain:
  both suites ended on that line and a crash report.

## Shared memory alone

Every hand-over between lanes is a store, a `barrier()` and a load, and a lane stores only to a texel of the four
it read. `check --validation=gpu` asks 59 checks and `--suite=far` 30, none failed. No shipped module holds a quad
operation any longer (`OpCapability GroupNonUniformQuad` stood in three), so the device's requirement for quad
subgroup operations in compute stages went with it.

- **Kernels**: three of 210 moved, `mipchain.comp`, `fsrlumapyramid.comp` and `fsrchangepyramid.comp`.
- **Pictures**: `shot --views=all --map --upscaler=off`, 0 of 82 moved. Four views under FSR
  (`seyda-neen-ship`, `balmora`, `vivec-canalworks`, `island-crossing`), every frame's hash the same: the means are
  summed in one order on both paths.

## Time

The release harness, each path a shader set (`--shaders`), a warm-up leg a side and then the sides in turn; the
medians over the legs of each leg's median and p99, in ms, from the records.

A high-end NVIDIA laptop GPU, 1920x1080, five legs a side of 1200 frames a place:

| place | row | quad swaps, median / p99 | shared memory, median / p99 |
|---|---|---|---|
| seyda-neen-ship | frame | 5.782 / 6.734 | 5.770 / 6.876 |
| seyda-neen-ship | `waves` | 0.0757 / 0.0868 | 0.0764 / 0.0874 |
| seyda-neen-ship | `upscale` | 0.3912 / 0.6830 | 0.3953 / 0.6953 |
| island-crossing | frame | 4.536 / 18.054 | 4.539 / 18.597 |
| island-crossing | `waves` | 0.0657 / 0.3134 | 0.0667 / 0.3147 |
| island-crossing | `upscale` | 0.3564 / 0.6328 | 0.3603 / 0.6236 |

The handheld (an AMD APU under RADV), 960x540, its GPU clock held, four legs a side of 600 frames a place:

| place | row | quad swaps, median / p99 | shared memory, median / p99 |
|---|---|---|---|
| seyda-neen-ship | frame | 47.564 / 51.784 | 47.555 / 51.898 |
| seyda-neen-ship | `waves` | 1.4819 / 1.5137 | 1.4829 / 1.5163 |
| seyda-neen-ship | `upscale` | 1.4606 / 1.4690 | 1.4674 / 1.4752 |
| island-crossing | frame | 26.599 / 75.375 | 26.623 / 74.772 |
| island-crossing | `waves` | 1.5127 / 1.6139 | 1.5167 / 1.6225 |
| island-crossing | `upscale` | 1.4812 / 1.5157 | 1.4878 / 1.5235 |
| island-crossing | `ground` | 1.0049 / 2.9649 | 1.0054 / 2.1329 |

- **The zones that hold a chain or a pyramid rise by 1 to 7 microseconds a frame**, 0.1 to 1.5% of the zone, on
  both cards. No frame row moves past the spread of its legs: the desk's frame p99 ranged 6.60 to 7.08 and 6.65 to
  7.26 at the ship, the handheld's 51.71 to 53.43 and 51.72 to 51.94.
- **The handheld's `ground` p99**, the fourth-longest of some 430 frames a leg: 2.85 to 2.98 on the four legs of
  quad swaps, 2.13 on three of shared memory's and 2.98 on its fourth, the zone's median the same on both. The zone
  holds a composite's bake and its BC7 encode beside the chain, and which of them the tail is was not read.

**Not measured**: AMD's Windows driver and the AMD integrated GPU.
