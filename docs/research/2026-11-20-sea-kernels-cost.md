# What the sea's kernels cost — 2026-11-20

Release builds at master `de4d4cccb0`.

`./omw release bench --views=seyda-neen-ship,seyda-neen-shore,vivec-canalworks`, the trace's kernels built with the
sea and without it (a probe that set `VisibilityVariant::mSea` false, the water left out of the picture), three legs a
side in turn after a warm-up, on the desk's NVIDIA laptop card. Medians of the legs' medians.

| place | frame, sea → none | water and media | the sea in the other stages |
|---|---|---|---|
| ship | 6.03 → 5.68 ms | 0.18 ms | 0.09 ms: `direct`, `filter0`, `landing`, `composite` |
| shore | 5.34 → 4.44 ms | 0.43 ms | 0.34 ms, most of it the shadow rays off the water |
| canalworks | 4.70 → 4.72 ms | — | — (no sea in the scene) |

The same on the handheld (`remote <handheld> bench --size=960x540`, the mages guild for a room with no sea):

| place | frame, sea → none | water and media | the sea in the other stages |
|---|---|---|---|
| ship | 47.92 → 44.29 ms | 2.42 ms | 1.1 ms: `direct` 0.43, `landing` 0.34, `bounce` 0.12, `filter0` 0.08 |
| shore | 35.24 → 28.75 ms | 4.22 ms | 2.25 ms: `direct` 0.92, `shadow` 0.36, `bounce` 0.26, `landing` 0.25 |
| mages guild | 28.98 → 28.98 ms | — | — |

The water's and the media's stages shade what sees water, which a tile classed by the sea keeps; what such a tile
class could save is the sea's code in the other stages on the dry tiles alone.
