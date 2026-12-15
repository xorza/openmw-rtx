# Pocket walls and what covers them — 2026-12-15

`ShapeFold::dropPockets` dropped a whole triangle once two of its four samples faced an earlier wall within reach
across a gap whose generalized winding number was below −0.75. Issue 107 showed what that leaves: holes in the walls
of the Dwemer dungeon kit Tamriel Data ships (Project Cyrodiil's Acharamz, Ratiocinatory, under the Fullrest Repack).
Measured at `93325d5dcf` with every drawable of vanilla's three archives and of the kit's `hf/` folder read through
`NifOsg::Loader` and folded alone, its normals left unsplit.

## Why a room reads as a pocket

A room is modelled as a shell turned inward, so its winding number is minus one wherever a player stands. In
`hf_in_rou_curv01.nif` (the curved corridor) it is −0.80 at the box's centre and −0.92 a hundred units off the wall,
and −0.94 in the three units between the wall and a pipe in front of it. Any surface within reach of a wall passes
the test: the wall at x = 240, two triangles of 11,835 and 15,948 units², faced a pipe's back strip of 441 and 617
units² three units off, and both triangles went.

## How much of what went has nothing in its place

For each dropped triangle, a 12-step grid of points, each asked whether a triangle that stays stands within reach
along the normal on either side:

| drawables the fold changed | 246, of 31,704 |
|---|---|
| of them, with a tenth or more of the dropped area bare | 80 |
| bare share, `hf_in_rou_curv01` / `hf_in_rou_corr02` | 70% / 67% |
| bare share, `bm_ka_throneroom` (largest drop, 233,258 units²) | 22% |
| bare share, `bm_ka_hall`, `in_akulacave00`, `in_v_palace_01`, `in_v_arena_01` | 32%, 45%, 16%, 54% |
| bare share, the ship's sail (`ex_de_ship.nif`, 19 triangles, 48,503 units²) | 0% |

Shot through `--show=albedo` at the corridor wall, the bare triangles are the issue's holes, the background colour
through them; with the pocket drop switched off the wall is whole. Shot at `seyda-neen-sail` with the drop switched
off, the sail carries the large black patches the fold was made for.

## The two rules tried against the same corpus

- **Drop only a triangle that stays covered**: the sail keeps all of its dropped area; every case above keeps its
  walls.
- **And only where the wall across is covered by the rest of the shape**, a thin shell both ways: the sail keeps
  98%; `bm_colony_house02`'s 46,304 units² of wall, wholly covered by trims a few units off but not covering them in
  turn, go from all dropped to none.

Taken together and exact (`SlabCover`), the fold changes 93 of vanilla's drawables instead of 214. The sail shot
under them shows no black patch.

## What it costs

Every vanilla drawable folded three times over and the fastest pass kept, debug flavour on the desk: 2.18 s for
3.23 M triangles before, 2.22 s after (+1.6%). The slowest drawable is the same 11,427-triangle mesh at 21.7 and
21.8 ms; no drawable's fold moved by more than a few percent.
