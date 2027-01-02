# HDR's darks against SDR's — 2026-12-30

Why dark rooms looked hazy in HDR, for `interface.md`, "Up to white, HDR shows the light an SDR display does". The
report is GitHub #132, which proposed a toe in PQ under 0.9 nits.

- **The light of one picture, three ways.** Up to white an HDR picture holds SDR's display values, so a `shot` of the
  SDR picture gives the light of both. Luminance at the tenth percentile, white at 203 nits, 1920x1080, no upscaler:

  | Place | Decoded at 2.2 | By the sRGB curve | The sRGB curve and the toe |
  |---|---|---|---|
  | `addamasartus` | 0.093 nits | 0.475 | 0.459 |
  | `akulakhan-chamber` | 0.028 | 0.153 | 0.088 |
  | `andrano-tomb` | 0.051 | 0.281 | 0.194 |
  | `balmora-mages-guild` | 0.050 | 0.352 | 0.307 |
  | `census-office-wall` | 0.185 | 0.527 | 0.486 |
  | `dubdilla-crystal` | 0.050 | 0.348 | 0.301 |
  | `heran-tomb-mist` | 0.502 | 1.066 | 1.103 |
  | `ilunibi-water-lights` | 0.131 | 0.533 | 0.534 |

- **The toe closed 0 to 25% of the gap**, as the mean distance in PQ over each place's darker half. The table's toe is
  computed; its shader, run in an HDR10 window at 1280x720 and read back, closed 5, 14 and 24% at `addamasartus`,
  `andrano-tomb` and `akulakhan-chamber`, where the computation gives 6, 15 and 24%.
- **What shows SDR at 2.2**: KWin 6.8.4 gives a window that names no colour space
  [a gamma of 2.2](https://github.com/KDE/kwin/blob/v6.8.4/src/core/colorspace.cpp#L443), and Lilium's
  [black floor fix](https://github.com/EndlesslyFlowering/ReShade_HDR_shaders/blob/master/Shaders/lilium__include/hdr_black_floor_fix.fxh)
  for HDR games encodes by the sRGB curve and decodes at 2.2 to emulate an SDR display.
- **Not measured**: the light that leaves a panel, and how Windows shows an SDR window in HDR, which is by the sRGB
  curve as [others report](https://github.com/ledoge/win11hdr-srgb-to-gamma2.2-icm).
