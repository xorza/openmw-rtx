# Shading made once a surface, measured

2026-12-01. What the shading's kernels came to on a low-end AMD integrated GPU's Mesa driver, compiled under
drm-shim, once a solid's gloss, its terminator's half and its relief's start are made once, a gather has one shape
of its sky, a path end's turn draws its own pair, the falloff is taken of the square, the tangent is a permutation,
and a draw's azimuth goes through `phasorAt` (`docs/architecture.md`, "A draw's azimuth goes through `phasorAt`").
Instructions, and the registers before scheduling; no kernel changed its wave's registers.

| kernel | instructions before | after | | registers before | after |
|---|---|---|---|---|---|
| `direct` | 6738 | 6691 | -47 | 95 | 95 |
| `direct maps` | 9825 | 9467 | -358 | 117 | 117 |
| `direct maps relief` | 11754 | 11174 | -580 | 126 | 126 |
| `direct sea` | 8154 | 7964 | -190 | 95 | 95 |
| `direct sea maps` | 11232 | 10713 | -519 | 117 | 117 |
| `direct sea maps relief` | 13179 | 12417 | -762 | 126 | 126 |
| `landing` | 9670 | 9652 | -18 | 91 | 89 |
| `landing maps relief` | 10729 | 10679 | -50 | 96 | 96 |
| `landing sea` | 10879 | 10819 | -60 | 91 | 89 |
| `landing sea maps relief` | 11931 | 11846 | -85 | 96 | 96 |
| `panes` | 8316 | 8271 | -45 | 182 | 182 |
| `panes maps` | 11353 | 11168 | -185 | 197 | 197 |
| `panes maps relief` | 12230 | 12033 | -197 | 191 | 191 |
| `panes sea` | 10529 | 10455 | -74 | 188 | 188 |
| `panes sea maps` | 13629 | 13377 | -252 | 203 | 203 |
| `panes sea maps relief` | 14450 | 14198 | -252 | 198 | 198 |
| `bounce maps` | 8660 | 8637 | -23 | 108 | 108 |
| `fog scatter` | 3270 | 3283 | +13 | 77 | 77 |

The one kernel that grew is the air's, whose three draws each took the phasor's quarter turns and saved nothing
elsewhere. The relief's three lights by one march's code are 242 of the instructions `direct maps relief` lost, the
sky's two legs by one call 160 of `direct sea`'s.

**What moved in the pictures.** The items that move no bit left all 84 vanilla pictures as they were. The falloff,
the tangent and the phasor round otherwise, and a rounding flips a draw's outcome at a pixel here and there: 32 of
the 84 moved, by a mean under 0.01 of 255 in every one and a mean difference of 0.12 at the most, so the level
of no picture shifted.

**A landing that keeps what its lobe did not reflect** (`docs/architecture.md`, "A landing's diffuse half keeps what
its lobe did not reflect") moves mapped content alone. Under a profile of PBR replacers, the 41 places' pictures with
the upscaler off: the rooms darker by 0.05 to 0.16% of their mean, the most a wall at arm's length at 0.36%, and no
picture out of doors by more than 0.01%.
