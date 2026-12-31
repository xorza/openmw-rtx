# The navigator's tiles by layers, and a border by size

What the work after `2026-12-31-the-preparation-made-cheaper.md` came to. Vanilla unless named, the release build, an
empty tile store, a high-end laptop.

## Where the time went before

| | places | threads | wall |
|---|---|---|---|
| high-end laptop | all 3,130 | 31 | 45.5 s |
| handheld | one in 8 | 7 | 31.0 s |
| 8-core Windows machine, PBR replacers | one in 8 | 15 | 14.7–16.2 s |

It is arithmetic everywhere: on Windows every core stays 99.9% busy, and the heap takes about 2%. The laptop takes as
long for the PBR replacers as for vanilla.

## The world built

`nav --build --cpus=all`, 31 threads, two runs each, turn about:

| | wall | CPU | outdoors, p99 | a room, longest | on disk |
|---|---|---|---|---|---|
| before | 44.1, 46.1 s | 1,273, 1,327 s | 1,192, 1,212 ms | 3.9, 4.3 s | 215.3 MiB |
| after | 32.6, 33.7 s | 920, 940 s | 904, 934 ms | 2.7, 2.9 s | 210.4 MiB |

On 15 threads, as the harness gives by itself, the world takes 50.4 s, and 61.1 s without the last step, the layers and
the border.

One tile in 400 of the world, `tiles/*/corpus`, medians:

| stage | one thread | 16 threads |
|---|---|---|
| voxels | 243 → 257 ms | 459 → 493 ms |
| polygons, voxels in lists | 1,039 ms | 1,962 ms |
| polygons, flat columns read in one pass | 877 ms | 1,684 ms |
| polygons, by layers with a border by size | 618 ms | 1,189 ms |

The fill pays 6–8% for the flat columns. The handheld and the Windows machine were not measured again.

## The ways kept

`nav --against` over every pathgrid edge, the same on vanilla and on the PBR replacers. "Round" is a way that is there
and leads round.

| | edges | no way: watershed | layers | round: watershed | layers |
|---|---|---|---|---|---|
| largest creature | 58,522 | 8,378 | 8,377 | 424 | 425 |
| person | 77,999 | 2,377 | 2,376 | 293 | 290 |
| smallest creature | 58,522 | 601 | 600 | 77 | 78 |

The trial lost eight ways. Five were a fault of the outlines, older than the layers, which they only showed: where a
third region touches one of two at a corner, the edge between the two was drawn in two ways. Mended, those five are
back. **The other three never led over the ground.** Neither mesh has any between the two nodes (Corprusarium 22-23,
Sha-Adnius 37-44, Vivec's Redoran Underworks 111-138), and the place nearest the goal moved by a column, past what
counts as there. Five more edges lead round where the way was direct.

A border by size moved no edge: with 16 columns for all, the ways found were the same lines. At 10 columns for every
size, the largest creatures had 541 edges worse.

## Tried, and no gain

- **A border drawn near the ground in height.** Along a tile's edge an outline has no corners but its ends, so it can
  lie over or under the ground it stands for. Holding it to a step brought back no way, made four more lead round, and
  took 1.6 MB more.
- **Spans of eight bytes in place of twelve** took as long.
- **The pass over eight columns at once**, by hand in SSE: some 6% of the whole.
- **Regions kept by their outline**: 6% at most, nearly all of it in the watershed that went.
