# The air's readers and the split blend, measured

2026-12-01. Two changes of `docs/architecture.md` ("A frame's air is traced for its readers", "A frame with a
sea composes in the cascade, and its split pixels are blended after it") on the two AMD hosts: the handheld at
1280x800, 300 frames a place, and a low-end AMD integrated GPU under AMD's Windows driver at 1280x720, 200 frames
a place, a leg at the ship, the guild and the crystal each, the frame's median in milliseconds.

| | handheld | AMD iGPU |
|---|---|---|
| before | 85.27, 54.61, 69.17 | 62.50, 47.81, 61.17 |
| the air for its readers, the lobe's stores, the shade's lights | 85.06, 54.85, 69.06 | 62.27, 48.64, 61.20 |
| the split blend | 84.45, 54.83, 68.91 | 61.74, 48.42, 60.87 |

The first row moves none of the three places past a leg's noise, as it should: each of them has fog, a lit puff or
a layer, so its air is traced as before, and what the change takes away is a picture's and a fogless cell's.

The split blend at the ship, the one place of the three with a sea: on the handheld `composite` 0.855 → 0.039 ms
and `filter3` 1.024 → 1.312, the store of the composed light a pixel in the last level, 0.53 ms of the frame; on
the AMD iGPU `composite` 1.187 → 0.041 and `filter3` 0.680 → 1.296, 0.53 ms. The pictures of the cells with water move by one
of 255 on up to 2% of their pixels with the upscaler off, the halves a split pixel's terms are read back as, and no
other picture of the 84 moves.
