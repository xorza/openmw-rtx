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

**Voxels are filled as lists, and read as flat columns.** 47% of all columns hold one floor and 30% two, so every reader
after the fill walks lists that serve almost none of them.

```cpp
// polygons/solidfield.hpp: each column's spans side by side, from the bottom up; never changed
class SolidField {
    FieldShape mShape;
    std::vector<std::uint32_t> mColumns;       // the first span of each, and one past the last
    std::vector<std::uint16_t> mLower, mUpper;
    std::vector<std::uint8_t> mAreas;
};

// polygons/solidbuilder.hpp: today's Heightfield with only its fill left
class SolidBuilder {
public:
    explicit SolidBuilder(const FieldShape& shape);
    void add(std::int32_t column, std::int32_t row, const SolidSpan& span, std::int32_t climb);
    SolidField finish() &&;
};

// polygons/openfield.hpp: `filters.hpp` and `openSpans` go
struct WalkerShape { std::int32_t mHeight, mClimb, mBorder; };
OpenField openGround(const SolidField& solid, const WalkerShape& walker);

// polygons/regions.hpp: sweeps row by row, then joins what lies nowhere over another
struct RegionSettings { std::int32_t mGroundLeast; };
[[nodiscard]] bool cutRegions(OpenField& field, const RegionSettings& settings);

// tile/agentvoxels.hpp: the radius and 3, what Recast asks; no wider than the setting
std::int32_t getBorder(const AgentVoxels& size, const BuildSettings& settings);
```

```
fillVoxels(geometry, settings, widest border of the sizes) -> VoxelField     once a ground
└─ rasterize(triangles, SolidBuilder&) ; finish
buildPolygons(field, water, size, settings) -> TileMesh                      once a size
├─ addWater(field, sheets) -> SolidField     only where there is water
├─ openGround(solid, walker)                 reads the size's own border and leaves out the rest
├─ erode
├─ cutRegions
└─ traceContours, buildPolygonMesh, addHeightDetail
```

**A mesh answers in the game's units.** A question goes through three layers today: `navigator/queries` converts, a file
pair of `mesh/` finds the start, `GraphSearch` searches. The middle one becomes one class, and four file pairs go.

```cpp
// mesh/meshqueries.hpp: in place of the struct, and of mesh/{findpath,raycast,findnearestposition,
// findrandompointaroundcircle}
class MeshQueries {
public:
    MeshQueries(const TileGraph& graph, const DetourSettings& settings, const BuildSettings& units);
    FoundPath findPath(const osg::Vec3f& halfExtents, const PathRequest& request, std::vector<osg::Vec3f>& path);
    std::optional<osg::Vec3f> raycast(
        const osg::Vec3f& halfExtents, const osg::Vec3f& start, const osg::Vec3f& end, Flags include) const;
    std::optional<osg::Vec3f> findNearest(const osg::Vec3f& place, const osg::Vec3f& reach, Flags include) const;
    std::optional<osg::Vec3f> findRandomNear(
        const osg::Vec3f& halfExtents, const osg::Vec3f& start, float radius, Flags include, float (*random)());
};

// graph/graphsearch.hpp: the last place a straight line gets to, with no buffer to run out of
std::optional<osg::Vec3f> raycast(const GraphPlace& from, const osg::Vec3f& to, const SearchFilter& filter) const;
```

`navigator/queries` keeps its four functions, which find the mesh of a size and hand the question on.

**The types that close faults:**

```cpp
// types/areatype.hpp: finite and from nought up; throws std::invalid_argument, which a script gets as its error
class AreaCost {
public:
    explicit AreaCost(float cost);
};
struct AreaCosts { AreaCost mWater, mDoor, mPathgrid, mGround; };

// navigator/navigator.hpp: in place of addAgent and removeAgent
bool setWalker(ObjectId actor, const AgentBounds& bounds);    // in place of the size it had
void removeWalker(ObjectId actor);

// store/placeindex.hpp: which place holds a tile; built whole, never changed, owned by the TileCache
class PlaceIndex {
public:
    PlaceIndex() = default;
    explicit PlaceIndex(std::span<const StoredPlace> places);
    std::optional<ContentStore::Key> findPlace(const ContentStore::Key& tile) const;
};
std::optional<PlaceIndex> TileStore::readIndex(const ContentStore::Key& content);
void TileStore::writeIndex(const ContentStore::Key& content, const PlaceIndex& index);
PlaceIndex NavMeshPreparation::finish(const ContentStore::Key& content);
```

```
World::prepareNavigation
├─ TileStore::readIndex  or  NavMeshPreparation::finish     -> PlaceIndex
└─ Navigator(settings, store, PlaceIndex, budget)  ->  TileCache
```

## Faults

Each was read in the code; none has been reproduced yet, so each starts with a failing test.

| fault | what happens | what closes it |
|---|---|---|
| a script's area cost below nought or not finite | the path search never ends, and the game hangs | `AreaCost` |
| an agent removed at another size than it was added; the player added twice at each change of race | its mesh stays, or goes while in use | `setWalker`, by actor |
| a place whose preparation failed | the index calls it prepared, so no later start tries again | the index is written only once every place stands; the session uses what there is |
| an index written while other threads may read it | safe by a comment alone | `PlaceIndex` |
| a navigation ray over more than 16 polygons | an open line reads as blocked | `raycast` answers a place |
| a walker over 255 voxels tall, about 1,700 units | an empty mesh, which is stored | 16-bit heights |
| ground 8,191 voxels above water, about 56,000 units | it is left out without a word | 16-bit heights; past them `BuildError::OutOfRange` |
| a tile posted while it is built, and still lacking | a loading screen waits up to 250 ms | a slot's due time is derived, below |
| `max tiles number = 0`, which the settings allow | a release build reads past an empty list | the fork's `navigatorsettings.cpp` takes 1 at the least, for the two path sizes too |
| a pathgrid edge to a point that is not there | the game reads out of bounds | the loader drops it |

**When a tile is due is worked out, never stored.** `TileSchedule` keeps a time a slot, and three places have to correct
it; `finish` does not. A tile the mesh lacks is due at once, any other an interval after its last build: both are known
from the slot. `mDue` goes, and `expedite` becomes `countRequired() const`.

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
- **The fill keeps its lists.** Appending every span and sorting them by column gave the same field with less code, and
  took 15% longer.
- **No regions are kept by outline.** That saved at most 6%, nearly all of it in the watershed that goes.
- **An actor names its walker** by its cell reference, as the physics keys it and an object names its shape in the
  scene already. Refused: a handle each actor holds, which needs a new home in upstream's classes.
- **The mesh keeps its own units inside.** One unit for all would drop the conversions left in `MeshQueries` and the
  gathering, but the searches and the height detail hold absolute tolerances, and the check against Detour to the bit
  would be lost.
- **"The same bytes" is asked on one system at a time.** Windows builds as many polygons from the same content with
  another digest; the system's own sine and cosine are the likely cause, not proven. No store moves between systems.
- **Upstream's files change in few lines** *(user)*: `worldimp.cpp` and `scene.cpp` for `setWalker`, seven calls;
  `nearbybindings.cpp` for `AreaCost`, four; `loadpgrd.cpp` for the edge, about four. Each goes to `UPSTREAM.md`.

## Plan

1. **Faults that touch no build**: `AreaCost`, `setWalker`, `PlaceIndex` with the failed place, the due time, the
   settings, the pathgrid edge. A failing test each.
2. **`MeshQueries`** and the ray without a limit. `nav --against` shows the paths as they were, and the ray has its
   test.
3. **`SolidField`**: the builder, water, the one pass, 16-bit heights. The corpus keeps its digest to the byte.
4. **What moves tiles, together**: layers and the border by size. `sVersion` goes up once, so each player's world is
   prepared once more. Judged by `nav --against` on vanilla and on the PBR replacers: no more edges lose their way than
   the eight of the trial, and each is looked at.
5. **Documents**: the decisions above go to `docs/navigator.md`, whose line that refuses "no delay for any tile the mesh
   lacks" is corrected, as `post` does that today; the measurements go to `docs/research/`; this file goes.
