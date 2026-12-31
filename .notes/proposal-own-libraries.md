# Proposal: Recast, Detour, rgbcx, MurmurHash3 and Base64 become the fork's own code

Four of the folders under `extern/` hold code the fork already changes, or would like to. There it is neither formatted
nor linted, its warnings and Recast's asserts are off, and most of what it can do is never asked of it. This moves them
to where their users are, cuts them to what the game calls, and holds them to the rules of all other code *(user)*.

It uses `openmw_add_library`, `libraries.txt`, `components/testing`, and a file of source rules a part.

**The rule: `extern/` holds what the fork takes as it is.** A library the fork has to change for its own ends moves to
`components/`, beside the one part that uses it, or to `components/misc` where several do.

**The move makes nothing faster.** All of it compiles with the tree's flags and link-time optimisation already. What it
buys is that Recast's stages, some 90% of a tile's build, become code that can be redesigned.

## What is wrong

- **Most of the choice is dead.** Counted by name from what the tree calls, some 6,400 lines of Recast's folder are
  never reached: layers, tile caches, sliced searches, dumps. rgbcx has 19 levels for BC1 and the game encodes at one.
  The compiler has the last word on both counts.
- **Asserts never run.** `RC_DISABLE_ASSERTS` is set in every flavour, though a debug build is where a broken contract
  in a tile should show.
- **Global state set up by hand.** `RecastGlobalAllocator` puts itself into two libraries' global hooks, and
  `initEncoders` fills rgbcx's global tables behind a `once_flag`.
- **A failure says nothing.** Every stage answers `false`, for a full region count as for a failed allocation, and the
  tile reports `RecastFailed`.
- **A tile in the mesh has two owners.** Detour's mesh points into bytes that `NavMesh` keeps beside it, and must be
  told to let go before they are freed.
- **The library graph does not see Recast.** It comes with what `openmw-nav-tile` links, so a rule by include name keeps
  it out of the scene, the store and the navigator.
- **One format, several readers.** BC7's partitions stand in the encoder and in the decoder. BC1's colours are worked
  out in rgbcx, in `blockdecode.cpp` and in `ColourBlock`. rgbcx floors BC1, BC4 and BC5, a step under what a card
  samples, where our own reader of BC3's alpha rounds.
- **Base64 reads outside its table.** `Decode` indexes 256 entries by a signed `char`, so a byte past 127 in a settings
  file reads before the first. A character outside the alphabet is taken as a value.
- **The log breaks a long message.** `Log` puts the level in a message's first byte, and `DebugOutputBase` cuts that
  byte off every piece it is handed. Boost.Iostreams hands on 4,096 bytes at a time, so each later piece of a longer
  message loses a character and gets a stamp and a level of its own. A line written to `std::cout` with no level loses
  one too.
- **`vcpkg.json` does not name all it is used for.** The tree includes Boost's `container` and `unordered`, which are in
  the set only because `boost-geometry` and others need them.

## The final form

```
components/nav/
├── types
├── polygons      new, was Recast: triangles to voxels to polygons
├── graph         new, was Detour: a tile as it is searched, the tiles joined, the search
├── tile          one tile, by way of both
├── scene, store, corpus
├── mesh          the tiles round the player, over graph
├── navigator
└── debugdraw     takes in what it calls of DebugUtils

components/rtx/
├── blockcodec    new, was rgbcx: one block of BC1 to BC5 or BC7
└── image         files and chains, over blockcodec

components/misc/      murmurhash3.hpp, base64.hpp and base64.cpp
components/testing/   base64.hpp, the encoder, which tests alone call
```

```
polygons ←── tile ──→ graph ←── mesh          blockcodec ←── image
                        ↑
                    debugdraw
```

`debugdraw` and `mesh` name `tile` as before, and neither new part of the navigator names another. Each new folder is a
library by `openmw_add_library`, so it enters `libraries.txt`, `forkFolders()`, the formatting, `omw tidy` and the
warnings with no line of its own.

### `components/nav/polygons`

A file a stage, in the order they run:

| file | was | main type or call |
|---|---|---|
| `heightfield` | `rcHeightfield`, `rcAddSpan`, `copyspans` | `Heightfield` |
| `rasterize` | `RecastRasterization.cpp`, the slope test | `clearSteep`, `rasterize` |
| `filters` | `RecastFilter.cpp` | `filterLowObstacles`, `filterLedges`, `filterLowCeilings` |
| `openfield` | `rcCompactHeightfield`, erosion | `OpenField`, `erode` |
| `regions` | `RecastRegion.cpp`, with its distance field | `cutRegions` |
| `contours` | `RecastContour.cpp` | `Contours`, `traceContours` |
| `polygonmesh` | `RecastMesh.cpp` | `PolygonMesh`, `buildPolygonMesh` |
| `heightdetail` | `RecastMeshDetail.cpp` | `HeightDetail`, `addHeightDetail` |

```cpp
// namespace Nav. Lengths in voxels are std::int32_t, areas std::uint8_t with nought for none.
struct FieldShape {
    std::int32_t mAcross;
    std::int32_t mRows;
    osg::Vec3f mLeast;
    osg::Vec3f mMost;
    float mCellSide;
    float mCellHeight;
};

/// Solid spans in columns, each column from the bottom up.
class Heightfield {
public:
    explicit Heightfield(const FieldShape& shape);
    void addSpan(std::int32_t column, std::int32_t row, const SolidSpan& span, std::int32_t climb);
    void addSpans(const Heightfield& from, std::int32_t raised);
    bool isEmpty() const;
};

struct TriangleView {
    std::span<const osg::Vec3f> mCorners;
    std::span<const std::int32_t> mIndices;
    std::span<const std::uint8_t> mAreas; // one a triangle
};

void clearSteep(const TriangleView& triangles, float slopeMost, std::span<std::uint8_t> areas);
void rasterize(const TriangleView& triangles, std::int32_t climb, Heightfield& into);
void filterLowObstacles(Heightfield& field, std::int32_t climb);
void filterLedges(Heightfield& field, std::int32_t height, std::int32_t climb);
void filterLowCeilings(Heightfield& field, std::int32_t height);

OpenField openSpans(const Heightfield& solid, std::int32_t height, std::int32_t climb);
void erode(OpenField& field, std::int32_t radius);

/// False where the field has more regions than sixteen bits name.
bool cutRegions(OpenField& field, const RegionSettings& settings);
Contours traceContours(const OpenField& field, const ContourSettings& settings);

/// None where the contours have more corners than sixteen bits name.
std::optional<PolygonMesh> buildPolygonMesh(const Contours& contours, std::int32_t cornersMost);
HeightDetail addHeightDetail(const PolygonMesh& mesh, const OpenField& field, const DetailSettings& settings);
```

`RegionSettings`, `ContourSettings` and `DetailSettings` hold the two or three numbers each stage takes today.

- **Two stages can fail, each for one reason, and the tile names it.** `BuildError` stays in `tile`, as the navigator
  reads it, and becomes `OutOfRange`, `TooManyRegions`, `TooManyCorners` and `TooManyPolygons`. What else answers
  `false` today is a failed allocation or a broken contract.
- **`rcContext` goes**, with its timers nobody reads, `RecastContext` and `BuildSettings::mMaxLogLevel`. What Recast
  calls an error though the tile is still made, as a column of more than 63 floors, is logged as `Debug::Warning`. Its
  warnings, hidden today, are `Debug::Verbose`.
- **Memory is `std::vector`'s**, and running out of it an exception, which the navigator already catches a tile at a
  time. The global allocator, its stack and its pointer arithmetic go, three headers of `tile`. `docs/navigator.md`
  found that a stack for all of Recast's memory saved nothing measurable; the one there is today, for its short-lived
  memory, is measured before it goes. If it pays, it becomes scratch the caller hands in, never a global.

### `components/nav/graph`

| now | then |
|---|---|
| `dtNavMeshCreateParams`, `dtCreateNavMeshData`, `dtMeshTile` | `GraphTileSource`, `GraphTile` |
| `dtNavMesh`, `dtPoly`, `dtLink` | `TileGraph`, `GraphPolygon`, `GraphLink` |
| `dtPolyRef`, `dtTileRef`, both `unsigned` | `PolygonRef`, `TileRef`, two types with a `None` |
| `dtNavMeshQuery`, `dtQueryFilter` | `GraphSearch`, `SearchFilter` |
| `dtStatus` | what each call can answer |

```cpp
// namespace Nav. Places are the mesh's own, its height second, as `toNavMeshCoordinates` makes them.

/// One tile: its polygons, their links and its tree, in one block it owns. Moved and never copied.
class GraphTile {
public:
    explicit GraphTile(const GraphTileSource& source);
};

class TileGraph {
public:
    explicit TileGraph(const GraphShape& shape); // a tile's side, and the most tiles and polygons a tile

    /// Joins it to the tiles round it. The place is free, and there is room.
    TileRef add(GraphTile&& tile);
    void remove(TileRef tile);

    const GraphTile* findAt(std::int32_t x, std::int32_t y) const;

    /// The tile's index in the graph, and the polygon's in the tile.
    PolygonIndices getIndices(PolygonRef polygon) const;
};

struct GraphPlace {
    PolygonRef mPolygon;
    osg::Vec3f mPlace;
};

class GraphSearch {
public:
    /// At most 65,535 nodes, what a node's index counts to.
    GraphSearch(const TileGraph& graph, std::int32_t nodesMost);

    /// None where nothing is in reach, or `place` is not finite.
    std::optional<GraphPlace> findNearest(
        const osg::Vec3f& place,
        const osg::Vec3f& reach,
        const SearchFilter& filter
    ) const;

    osg::Vec3f getNearestOn(PolygonRef polygon, const osg::Vec3f& place) const;

    /// The polygons from `from` as near to `to` as the search gets, in `into`: the last is `to`'s where it got there.
    std::span<const PolygonRef> findPath(
        const GraphPlace& from,
        const GraphPlace& to,
        const SearchFilter& filter,
        std::span<PolygonRef> into
    );

    /// How many corners the way over `path` has, no more than `into` holds.
    std::size_t findCorners(
        const osg::Vec3f& from,
        const osg::Vec3f& to,
        std::span<const PolygonRef> path,
        std::span<osg::Vec3f> into
    ) const;

    /// The polygons a straight line crosses, in `into`. None where `to` is not finite.
    std::span<const PolygonRef> raycast(
        const GraphPlace& from,
        const osg::Vec3f& to,
        const SearchFilter& filter,
        std::span<PolygonRef> into
    ) const;

    std::optional<osg::Vec3f> findRandomNear(
        const GraphPlace& around,
        float radius,
        const SearchFilter& filter,
        float (*random)()
    );
};
```

- **A search that uses the node pool is not `const`.** Detour's are, and write to it through a pointer.
- **The store keeps `TileMesh`**, and a `GraphTile` is made of it at each load, so its layout is free to change. The
  magic, the version and the byte swapping go, and so does the pass that parses the bytes again.
- **`tile` makes a `GraphTile`** where it made `TileBytes`: `Result<GraphTile, BuildError> makeGraphTile(...)`, which
  still refuses one of too many polygons. `NavMesh::Slot` and `NavMesh::Left` lose their bytes.
- **A script's place is refused in one door.** `findNearest` answers none for one that is not finite, and every other
  call starts from what it answered; `raycast`, whose far end is free, asks again.
- **The statuses Lua names stay**, though three can no longer be met: the API is scripts'.
- **`DebugUtils` ends in `debugdraw`.** `Nav::DebugDraw` is the only class behind `duDebugDraw`, so the interface goes.
  The arc, the circle and the slope's colours become its functions.
- **The overlay asks by position**: `createNavMeshTileGroup(const MeshQueries&, const TilePosition&, ...)`, so
  `mwrender/navmesh.cpp` names nothing of the graph. It makes a search for each tile it draws to colour what that search
  visited, and never searches. The search goes, with `NavMeshTileDrawFlagsClosedList`.

### `components/rtx/blockcodec`

```
bc1.hpp, bc1encode.cpp, bc1decode.cpp      colour, as BC1 and as the half of BC2 and BC3; ColourBlock
blockalpha.hpp, .cpp                       BC2's alpha, and BC3's, which BC4 and BC5 are made of
bc7.hpp, bc7encode.cpp, bc7decode.cpp
bc7format.hpp                              partitions, weights and anchors, for both
```

```cpp
// namespace Rtx

/// Sixteen RGBA8 texels along rows from the top left.
using BlockTexels = std::array<std::uint8_t, 64>;

/// Whether a block may spell three colours and a hole, which is BC1's alone.
enum class Bc1Palette : std::uint8_t { FourColours, ThreeOrFour };

/// The modes a search may take: a normal map's block is made in one, 5 where it holds a height and 6 where it does not.
enum class Bc7Modes : std::uint8_t { Every, Mode5Alone, Mode6Alone };
enum class Bc7Error : std::uint8_t { LumaAndChroma, EachChannel };

void encodeBc1(const BlockTexels& texels, Bc1Palette palette, std::span<std::byte, 8> into);
void encodeBc2Alpha(const BlockTexels& texels, std::span<std::byte, 8> into);
void encodeBc3Alpha(const BlockTexels& texels, std::span<std::byte, 8> into);
void encodeBc7(const BlockTexels& texels, Bc7Modes modes, Bc7Error error, std::span<std::byte, 16> into);

void decodeBc1(std::span<const std::byte, 8> block, Bc1Palette palette, BlockTexels& into);
void decodeBc2Alpha(std::span<const std::byte, 8> block, BlockAlpha& into);
void decodeBc3Alpha(std::span<const std::byte, 8> block, BlockAlpha& into);
void decodeBc7(std::span<const std::byte, 16> block, BlockTexels& into);
```

- **One quality, the one the game encodes at.** The other 18 levels go, with their flags, the vendor approximations and
  black drawn as a hole. The table of likely orderings keeps the first 20 of its 128 columns, 39 KB of 248.
- **The tables are the compiler's work**: `static constexpr`, so `initEncoders` and both `init` calls go.
- **One reader a format.** `ColourBlock` moves here from `image` and is the only one that takes a BC1 block apart.
  `decodeBc1` rounds its four colours to bytes, and `decodeFourColours` goes. BC4 and each half of BC5 are read by
  `decodeBc3Alpha`. `decodeBlocks` stays in `image`, as it takes a format.
- **`openmw-components` no longer links the encoder**; `openmw-rtx-image` names `openmw-rtx-blockcodec`.

### `components/misc`

```cpp
// murmurhash3.hpp, a header alone, as the SPIR-V tools hash and link nothing of the components
DigestWords murmurHash3(std::span<const std::byte> bytes, const DigestWords& seed);

// base64.hpp: none where a length or a character is not Base64's, or padding stands before the end
std::optional<std::string> decodeBase64(std::string_view text);
```

- **Every hash stays what it is.** Content keys are made of it. `HashState` goes on taking a run in pieces of `INT_MAX`.
- **`Files::getHash` adds to a `HashState`**, the same chain it spells out today.
- **Base64 is written anew**, both ways, from [RFC 4648](https://www.rfc-editor.org/rfc/rfc4648), so no licence is owed
  for thirty lines.
- **These are upstream's files** *(user)*. An upstream change to either is a conflict, to be read and mostly dropped.

### `components/debug`

Boost.Iostreams goes *(user)*, and a buffer of ours takes its place, in a file of its own so that a test reaches it:

```cpp
// logbuffer.hpp, namespace Debug

/// Gathers what a stream is given until its flush, and hands it on as one message.
class LogBuffer : public std::streambuf {
protected:
    /// `level` is `All` for a message that began with none, whose text is then whole.
    virtual void write(Level level, std::string_view text) = 0;
};
```

- **The level is read once a message**, and only from a byte that is one.
- **A message is handed on at 1 MiB, flushed or not**, so a stream nobody flushes stays bounded. What follows keeps its
  level and loses nothing.
- **`DebugOutputBase` derives from it**, and stamps, splits and writes lines as before. The pragma for MSVC goes with
  Boost's headers.
- **`vcpkg.json` loses `boost-iostreams` and names `boost-container` and `boost-unordered`.**

## What holds it

| | must stay the same | held by |
|---|---|---|
| polygons | every byte of every tile; `TileStore::sVersion` stays | `DetourNavigatorTileVersionTest`; the digest `omw release micro nav` prints over a corpus of the content's own tiles |
| graph | every answer | the navigator's tests; `omw release nav --against` |
| blockcodec | every block encoded, and until the rounding every texel decoded | the digests in `RtxChainBuildTest` |
| hash | every digest | `HashStateTest`, against values recorded before the move |

Digests of paths the game never takes go with the paths: black as a hole, every ordering, and the odd BC7 weights.

Speed is held by `micro nav` and the chain bench, before and after each batch that changes more than names.

**Licences.** Recast's is zlib: each file keeps its notice and says that it was altered. Its text moves to
`files/licenses/recastnavigation.txt`, beside rgbcx's two, which stay. MurmurHash3 is in the public domain.

**Lines of upstream's files** that the moves need: `components/files/hash.cpp`, `components/settings/parser.cpp`,
`apps/openmw/mwrender/navmesh.cpp`, and the lists in `extern/CMakeLists.txt`, `components/CMakeLists.txt` and
`apps/components_tests/CMakeLists.txt`. The log's buffer takes lines of `components/debug/debugging.cpp`. The log level
goes from `components/debug/debugging`, `apps/openmw/main.cpp`, `engine` and `mwworld/worldimp`.

## Not moved

- **The input library (oics) and the video player.** OpenMW wrote or keeps them and still changes them, and the fork
  wants nothing new of either. oics comes when the controls are reworked.
- **osgQt**, which the editor alone uses, and **sol3**, 33,000 lines of templates with an upstream of their own.
- **FidelityFX's headers**, which are replaced whole by a later tag.

## Decisions

- **Recast and Detour are two libraries, not more files in `tile` and `mesh`.** The graph then proves what a rule by
  include name held: the scene does not name `openmw-nav-polygons`, so including it fails `SourceTreeTest`. The rule
  `recastIsTheTilesAndTheMeshsAlone` goes from `nav/sourcerules.cpp`.
- **They are held as any other component** *(user)*: no `-w`, no `.clang-tidy` of their own, no part left out of the
  format, and asserts on in debug. An exception is one line's, with its reason. The commit that only moves the files
  still warns; the batch ends with none.
- **They are named by what they do.** `recast` and `detour` tell a reader nothing, and `Nav::NavMesh` and
  `Nav::TileMesh` are taken, so Detour's mesh is a graph of tiles.
- **The graph owns its tiles.** Detour takes a block of bytes because its tiles may come from a file. Ours never do, so
  the bytes, and the borrow of them, go. The cost: none, as a tile is still one allocation, made outside the mesh's
  lock.
- **`polygons` knows no `BuildError`.** That is a tile's word, and the navigator would have to name `polygons` to read
  it.
- **`blockcodec` stands under `components/rtx`**, since the ray tracer is its one user: the rule of the general parts.
- **The codec's tables are `constexpr`.** Refused: `openmw_rtx_table`, as the blue noise has it. Its maker would need
  BC7's weights from `blockcodec`, which would wait on the table the maker makes: a cycle. The loops as rgbcx has them
  pass the steps Clang allows a constant, so each table is made by first noting which endpoints reach each value. Tried
  on the BC1 tables, the BC7 endpoints and mode 6's quantizer: the same tables, within the default limits of Clang and
  GCC. MSVC is not tried.
- **A decoded block is rounded to the nearest byte, whatever its format.** `docs/content.md` decided that for BC3's
  alpha, against rgbcx's floor. It moves the chains made of a BC5 normal map, and a picture of the interface by a step
  at most. What the encoder believes a card shows stays rgbcx's, or every encoded block would change.

- **The log's buffer is ours** *(user)*. Refused: a larger one of Boost's, which moves the length a message breaks at
  and keeps four such buffers in memory.
- **`OPENMW_RECAST_MAX_LOG_LEVEL` goes** *(user)*. The stages log as the rest of the game does, so
  `OPENMW_DEBUG_LEVEL` shows their messages. Refused: a level handed to each stage for its log alone.

And of what is written already:

- **`docs/build.md`, "Recast stands in `extern/`"**: replaced by the rule above. The cost grows: a later fix to Recast
  is read and written again by hand, as neither names nor files match.
- **`docs/content.md`, "Refused: an encoder of our own"**: the search stays Geldreich's and the code is ours. What stays
  refused is a new search.
- **`docs/navigator.md`, "each knows one of the engines it stands on"**: the engines are now `polygons`, `graph` and
  physics, and `tile` alone knows two.

## Plan

Each batch builds and passes on its own. Where one moves files, a commit moves them as they are, and the next changes
them, so their history can be followed.

1. **The log's buffer**, which waits on nothing. Tests: messages of 4,094, 4,095 and 10,000 characters come out
   whole, one past 1 MiB loses nothing, and a line with no level keeps its first character. The dependency set is built
   and published again for the change to `vcpkg.json`.
9. **The documents**: the three above, `docs/architecture.md`, `AGENTS.md` with the rule for `extern/`,
   `.notes/UPSTREAM.md`, and this file deleted.

Batches 1 to 5 touch nothing of the navigator's. The gate runs once, after the last.

Clang-tidy counts some 3,000 findings in Recast's folder and 2,200 in rgbcx today. Cutting comes first in both, so that
nothing is mended that is about to go.

## Changed

- **`graph`: no `TileRef`.** A tile is added and taken away by its place, of which a graph has one each, so nobody holds
  a tile's number and none can be stale. `findAt` answers an index, which the islands count their polygons by.
- **`graph`: `SearchFilter` takes `AreaCosts` whole, and a polygon's flags follow from its area** (`getFlags`, in
  `types`). The source of a tile carries no flags that could disagree with its areas.
- **`graph`: a tile's tree breaks ties by the polygon's number.** Detour left them to `qsort`, whose order is the C
  library's, so two systems could find two polygons for a place nearest to a corner both share. Otherwise the answers
  are Detour's to the bit: 216,000 nearest places and 74,000 paths, with their corners, rays and random places, over
  the content's own tiles.

## Found

- **A place at a tile's least corner finds polygon 0 however far off that lies.** `GraphTile::makeTree` makes room for
  `2n` nodes, as Detour does, where a tree of `n` leaves has `2n - 1`: the last stays a leaf of nought at that corner.
- **A place far over or under a tile, or beside it, finds polygons past its reach.** `GraphTile::findNearest` clamps
  the box it asks for to the tile's, so a box that does not meet the tile's becomes one at its edge.
- **A huge reach hangs the game.** `GraphSearch::findNearest` walks every place for a tile its box covers, there or not:
  a script's `destinationTolerance` of 1e9 covers some 10^12, and past 2^31 tiles the cast to an integer is undefined.
