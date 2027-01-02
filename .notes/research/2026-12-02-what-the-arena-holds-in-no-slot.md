# What the content arena holds in no slot — 2026-12-02

What the bytes the arena holds outside any slot are made of, and what a shorter piece gives back. Release builds at
master `0074415306` with a temporary log of the ledger by class, `tour --every=1 --expected=pbr` on the PBR
replacers' profile, on the desk's high-end NVIDIA laptop GPU under `--memory-budget`. The handheld was off the
network, and none of this has flown there.

## By what it is

Legs 1 to 12 under a budget of 5400 MiB, a cap of 4397: the samples of a flight with the plan within 3% of the cap,
their medians. 4352 MiB held, 3795 of it in live slots.

| a slab of | classes | of one slab | used, MiB | free slots, MiB | tails, MiB |
|---|---|---|---|---|---|
| one 4 MiB piece | 78 | 72 | 394 | 270 | 16 |
| 8 MiB | 2 | 0 | 275 | 11 | 14 |
| 16 MiB | 2 | 0 | 493 | 20 | 15 |
| 32 MiB | 2 | 0 | 661 | 28 | 35 |
| a chunk | 2 | 0 | 1706 | 46 | 41 |
| a block of its own | 4 | 1 | 320 | 0 | 0 |

- **Half of it is the least a class takes**: 72 classes hold one piece each, textures of a few kibibytes and the
  buffers of small structures, a handful of slots to a class, 256 MiB free in them.
- **No chunk stood free, and 30 to 60 MiB of pieces**: the used slots packed at the fewest slabs a class stand in
  488 MiB more than they hold, and the arena held some 520 to 560 more. What is in no slot is the rule's, and not
  slabs left where they fell.
- **The tails are 120 to 135 MiB at every sample**, 1.6% to 5.5% of a slab by its class.
- **Past the cap's reach the figure is another thing**: where content left and the plan stood 800 to 1300 MiB under
  the cap, the arena kept its chunks and 1067 to 1229 MiB of free slots.

## Priced by rule

The same samples, each class's used slots packed into its fewest slabs under another piece and another count of
slots a slab holds at the least: MiB over the used slots.

| piece | eight slots | four | two |
|---|---|---|---|
| 4 MiB | 488 | 888 | 1171 |
| 1 MiB | 285 | 713 | 1109 |
| 256 KiB | 251 | 679 | 1087 |

Fewer slots to a slab is more over, as a tail is the larger share of a shorter slab. A slab of an exact count of
pieces, no power of two, is priced at 171 for a piece of a mebibyte and 92 for one of 256 KiB, with no count of
what such slabs leave between them in a chunk.

## A piece of a mebibyte, flown

One build with the piece's length read at its start, flown 4 MiB, 1 MiB, 4 MiB, 1 MiB under the budget of 5400:

| a flight | 4 MiB | 1 MiB |
|---|---|---|
| held in no slot, median past the first legs, MiB | 653, 661 | 509, 495 |
| in live slots, MiB | 3717, 3710 | 3815, 3815 |
| measured frames a mesh stood nothing | 55, 76 | 5, 0 |
| measured frames a stand-in drew | 222, 210 | 156, 158 |
| bytes copied, MiB | 443, 497 | 383, 431 |
| drains given up | 20, 23 | 17, 12 |
| the frame's median, ms | 2.38, 2.44 | 2.42, 2.41 |
| the legs' p99 median, ms | 17.7, 17.1 | 18.1, 18.2 |
| `update`'s p99 over its median | 30.7, 29.7 | 31.7, 32.1 |

- **Some 150 MiB less in no slot and 100 MiB more in live slots**, three quarters of what the pricing gave.
- **No cost a flight shows**: the frame's median is one figure. The p99 follows the speed the machine ran at that
  hour, `update`'s p99 at 29.7 to 32.7 times its median over four flights of the longer piece that day and 31.5 to
  32.1 over four of the shorter. Two flights of a build with the shorter piece compiled in stood 6% slower at every
  stretch, `update` among them, beside an earlier flight of the longer: the hour's, as the one build shows.
- **The ledger's searches are 0.04% of a flight's samples against 0.02%**, legs 9 to 11 under `perf`.

Legs 9 to 11 under a budget of 4000, a cap of 2996, where shown textures are lowered, one flight each: 69, 61 and
41 below their want at a leg's most against 26, 24 and 6, and a finding of it on three legs against two.
