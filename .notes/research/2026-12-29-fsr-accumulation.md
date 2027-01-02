# FSR accumulation — 2026-12-29

FSR's accumulation pass now runs in groups of 16×8 pixels, clamps each colour tap once, and has each lane work out one
weight of the Lanczos table. The release harness visited the ship, the ship at dawn and the guild; a triple follows
those views, and a range spans the changes in the three. The hosts and the spread of repeated controls are in [the stage
traffic note](2026-12-29-stage-traffic.md#repeated-controls). A GPU timestamp stood between the SDK's passes; the last
interval is the accumulation, its table included. The integrated card was read within one of its two clock states, told
apart by the air pass.

## The form chosen

| host | FPS | accumulation, ms | change |
|---|---|---|---|
| desk | 195.00 → 195.93 | 0.218 / 0.220 / 0.230 → 0.205 / 0.208 / 0.216 | −6.2% to −5.6% |
| handheld | 13.50 → 13.51 | 1.776 / 1.782 / 1.777 → 1.702 / 1.707 / 1.703 | −4.2% |
| integrated | 20.56 → 20.61 | 0.994 / 0.998 / 1.823 → 0.872 / 0.875 / 1.695 | −12.3% to −7.0% |

- **The clamp was done twice**: the SDK's
  [upsample](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v1.1.4/sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_upsample.h)
  clamps the nine taps' coordinates before it asks for the colour, and the callback guarded them again. The callback
  also serves the input's preparation, whose extra lanes at the edge still need a zero outside the frame. At 8×8 the
  single clamp alone is −5.1% to −4.0%, −3.1%, and −5.4% to −5.0%.
- **A group of 128 lanes makes the table's 128 weights in one turn**; the 8×8 group took two, and in a group of 256 half
  the lanes wait for the rest.
- **A lane that indexes its weight directly** saved several microseconds over the loop on both AMD cards and nothing
  outside the desk's noise.

Every rendered channel matched the original program over 100 frames at FSR Quality and native size. A moving view at
865x545, whose last group has one active pixel, agreed too.

## What was refused

- **Groups of 256 lanes**: the handheld +2.6% to +2.9%.
- **8×16 and 32×4**: within the noise of 16×8 on every host.
- **The colours read into shared memory first**: the handheld +5.0% to +8.3%, the desk to +3.3%.
- **The lock read before it is cleared**: nothing beyond noise on any host.
- **The lock history and the display output in one image**: 8.192 MB of the 52 MB the upscaler writes a frame on the
  handheld at 1280x800. The
  [accumulator](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/blob/v1.1.4/sdk/include/FidelityFX/gpu/fsr3upscaler/ffx_fsr3upscaler_accumulate.h)
  stores one colour in both, with a lock in the first's alpha. The sprite pass composites into the second in place, so
  one image would feed the next frame the sprites and a false lock. It was not timed.
