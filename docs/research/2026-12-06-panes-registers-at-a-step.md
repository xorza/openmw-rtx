# What `panes` holds where a hit's inverse is made — 2026-12-06

`RtxVisibilityKernelsTest.noKernelSpillsPastItsCeiling` failed under AMD's Windows driver on an AMD integrated GPU:
`panes maps` at 234 registers against 192, the figure `2026-12-03-resolve-order-registers.md` left it at. Master
`c7fee9b539`, one binary and a shader set a row (`--shaders`), `bench --frames=1` compiling every pipeline;
`numUsedVgprs` there, the wave's registers under RADV for the handheld's chip under Mesa's drm-shim, and the register
count on a high-end NVIDIA laptop GPU.

## What moved it

The scene's space begun at the corner of the cell grid nearest the eye (`bef32623b4`): `toWorldOf` adds an
instance's anchor to its row's translation and `toObjectOf` takes it off the inverse's. Each set below computes
what master computes but the first three, which leave the anchor out of one transform or both.

| set | `panes maps` | `panes maps relief` | what else moved from master |
|---|---|---|---|
| master | 234 | 192 | — |
| no anchor | 192 | 192 | `direct` 112 → 126, `landing maps relief` 109 → 96, `paint sea` and `unbounced` by one to three |
| the anchor in `toWorldOf` alone | 192 | 234 | `paint sea` and `unbounced` by one to four |
| the anchor in `toObjectOf` alone | 192 | 234 | `paint sea` and `unbounced` by one or two |
| the mesh's fetches ahead of both transforms | 192 | 234 | — |
| the place made ahead of the edges | 192 | 192 | `direct sea` 112 → 126, `unbounced sea maps relief` 95 → 96 |
| the inverse made where the place reads it | 192 | 192 | — |

`panes` with neither stands at 192 and the three with a sea at 248, 256 and 256 in every set.

- **The anchor is the cause and costs no count of registers**: without it both kernels stand at 192, and with
  either half of it alone the other kernel stands at 234.
- **192 is a step that compiler fits a kernel to where it can, and some 234 what the kernel holds where it cannot**:
  three `panes` kernels of different code report 192 exactly, whose peaks before scheduling are 182, 197 and 191 on
  RADV, and a kernel that leaves 192 lands at 233 or 234 and nowhere between. `direct` at 112 or 126 and `landing
  maps relief` at 96 or 109 are the same step a tier lower.
- **RADV never held the anchor at the peak**: `panes maps` 197 and `panes maps relief` 191 before scheduling on
  master, the figures of 2026-12-03, and 256 and 192 given.

## What was taken

**The inverse made where the place reads it** (`committedHit`): `toObjectOf` as `placeOf`'s argument, as
`placedHitOf` has it, where it was made beside `toWorldOf` ahead of the mesh's fetches. Nothing but `placeOf` reads
it.

- AMD's Windows driver: `panes maps` 234 → 192 and no other kernel's registers.
- RADV: no kernel's registers, given or before scheduling.
- NVIDIA: `bounce sea` 78 → 77 and no other kernel's.

**A kernel fitted to a step stands a line from the next**: the order of 2026-12-03 took both kernels to 192 and the
next change to a hit's transforms took one back within three days. Refused for now: the ceiling of `panes` with a
mod's maps raised to what it holds, 256, four waves for five, which that note measured at 1.533 against 1.329 ms
of `panes` in a mapped guild.
