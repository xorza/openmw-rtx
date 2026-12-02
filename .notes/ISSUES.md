# Open issues

- **The handheld's PBR tour outruns cells with no crossing given up**: `tour --every=1 --expected=pbr --legs=1-12` on
  the handheld, flown with either half of the arena's fix alone, stood no crossing its ten seconds and still reported
  three cells of column 0 at leg 7 (`land--11,3`) in both flights and three of column 17 at leg 6 (`land-22,0`) in
  one: no frame of those columns drew the world whole. Five flights before the fix outran column 0 never. Not flown
  with the whole fix: the handheld left the network during the third flight.

- **A view's slots stand among the world's and move at no hand-over but their own**: on the handheld's PBR tour a
  view's scene of 37 textures and 21 meshes held a slot in 7 of the 11 chunks cut into small slabs and in 4 medium
  chunks, none of which the world's hand-over may drain, for the whole flight.

- **A medium class holds a chunk for a handful of textures**: on the handheld's PBR tour fifteen medium classes each
  held one 64 MiB chunk for 2 to 30 textures (2 of 34 slots, 3 of 21, 4 of 51, 7 of 78), some 800 MiB free inside
  4 GiB of medium chunks under a cap the content filled.

- **The PBR profile's expectations no longer name the Argonian necks**: `files/rtx/expected/pbr.cfg` lost its two
  sections at `fcbedd4054`, and the handheld's copy of the content still refuses `tx_b_n_argonian_f_n.dds` and
  `tx_b_n_argonian_m_n.dds` and fails `textures-readable` twice, three faults a flight under `--expected=pbr`.
