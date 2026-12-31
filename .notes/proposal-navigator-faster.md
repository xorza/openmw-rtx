# Proposal: the navigator's tiles built with a quarter less work and less code, and its open faults closed

The first start builds the navigation tiles of the whole world behind its loading screen. This makes that cheaper,
takes code out while doing so, and closes the faults a review of `components/nav` found. *(user)* marks a decision the
user took.

## What was measured

The release build, an empty store, 2026-12-31. The Windows machine built the PBR replacers, the others vanilla, which
take a laptop the same time.

| today | places | threads | wall |
|---|---|---|---|
| high-end laptop | all 3,130 | 31 | 45.5 s |
| handheld | one in 8 | 7 | 31.0 s, so about 4 min for all |
| 8-core Windows machine | one in 8 | 15 | 14.7–16.2 s, so about 2 min for all |

**It is arithmetic on every machine, not waiting.** On Windows every core stays 99.9% busy, and its heap takes about 2%.
So a gain has to be work left out.

A throwaway copy tried each change on the laptop. **All of them together build the world in 33.6 s in place of 45.5 s,
with 28% less processor time.** That run gave the largest creatures the narrow border too, so the real gain is a little
smaller.

| change | processor time | code | tiles |
|---|---|---|---|
| regions by layers, in place of the watershed | −13% of the whole | about 190 lines for 500 | moved |
| three filters and the opening as one plain pass | −6% of the polygon stage | one function for four | the same bytes |
| a border of 10 columns, in place of 16 | about −10% of the whole | the same | moved |

**The layers lose no more ways than the watershed.** Over every pathgrid edge of the world, at three sizes:

| no way over an edge | of | watershed | layers |
|---|---|---|---|
| largest creature | 58,522 | 8,378 | 8,377 |
| person | 77,999 | 2,377 | 2,378 |
| smallest creature | 58,522 | 601 | 603 |

Of 195,043 edges eight lost their way, six found one, and five more lead round where the way was direct. The paths take
the same time to find, and the meshes are 2% smaller.

**A narrow border must follow the size.** At 10, a person and the smallest creature lost no way. The largest got other
paths, 541 of them worse, because a border holds a walker's radius down to three columns less than itself.

## Target

```cpp
// polygons/regions.hpp: sweeps row by row, then joins what lies nowhere over another
struct RegionSettings { std::int32_t mGroundLeast; };
[[nodiscard]] bool cutRegions(OpenField& field, const RegionSettings& settings);

// tile/agentvoxels.hpp: the radius and 3, what Recast asks; no wider than the setting
std::int32_t getBorder(const AgentVoxels& size, const BuildSettings& settings);

// polygons/openfield.hpp: `openGround` reads the size's own border and leaves out the rest
struct WalkerShape { std::int32_t mHeight, mClimb, mBorder; };
```

## Decisions

- **Regions are cut by layers** *(user)*, and each player's world is prepared once more for it. Recast's own notes call
  the watershed best for a mesh built ahead with large open ground, and layers the "good choice to use for tiled navmesh
  with medium and small sized tiles"
  ([Sample_SoloMesh.cpp](https://github.com/recastnavigation/recastnavigation/blob/v1.6.0/RecastDemo/Source/Sample_SoloMesh.cpp)).
  Ours are such tiles, and the trial bears it out. Refused: monotone sweeps with today's tidying, as fast but with 15
  worse edges, more polygons and more code. The setting `region merge area` is then read by nothing.
- **The border is the walker's radius and 3 columns**, Recast's own rule. It lands with the layers, so tiles move once.
- **The one pass is plain code.** Eight columns at once by hand saved about 6% more of the whole, for some 300 lines of
  SSE. It gives the same bytes, so it can come later without moving a tile.
- **No regions are kept by outline.** That saved at most 6%, nearly all of it in the watershed that goes.
- **The mesh keeps its own units inside.** One unit for all would drop the conversions left in `MeshQueries` and the
  gathering, but the searches and the height detail hold absolute tolerances, and the check against Detour to the bit
  would be lost.
- **"The same bytes" is asked on one system at a time.** Windows builds as many polygons from the same content with
  another digest; the system's own sine and cosine are the likely cause, not proven. No store moves between systems.

## Changed

- **`AreaCost` converts from a float and back by itself**, as every caller sets and scales it as a number, so no upstream
  file changed for it.
- **`MeshQueries` also says whether two polygons are joined and hands out its graph**, as the islands' test and the
  overlay ask in polygons. The islands stand beside the graph in `NavMesh`, which changes both.
- **A straight line crosses no more polygons than a search looks at**, 65,535, so a loop over it has a bound.
- **Water is laid on a field of its own only where there is some**, and a dry tile is opened from the filled one with no
  copy. The polygon stage takes 14% less than before and the fill 10% more, 9% less for the two on 16 threads.

- **The voxels are still filled at the setting's border, and each size opens its own out of them.** At the widest border
  of the sizes that share a tile, a column's edge would round another way, and one key would stand for two meshes.
- **An island is dropped as a whole, of whatever areas it is made**, as the watershed's tidying did. The trial dropped a
  layer by its own ground, and with it a strip of water between two shores.

## Found

- Two regions draw the edge between them in two ways where a third touches one of them at a corner, so no polygon of the
  one is joined to one of the other (`polygons/contours.cpp`). Five of the eight ways the trial lost were lost to it.

## Declined

- **Trying a place whose preparation failed again at every start.** Play builds its tiles as it comes there and keeps
  them, so a failure costs that once. A damaged plugin would cost every start the seconds of keying the whole world.

## Plan

1. **Documents**: the decisions above go to `docs/navigator.md`, whose line that refuses "no delay for any tile the mesh
   lacks" is corrected, as `post` does that today; the measurements go to `docs/research/`; this file goes.
