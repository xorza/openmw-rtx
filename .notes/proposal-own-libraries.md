# Proposal: Recast, Detour, rgbcx, MurmurHash3 and Base64 become the fork's own code

Four of the folders under `extern/` hold code the fork already changes, or would like to. There it is neither formatted
nor linted, its warnings and Recast's asserts are off, and most of what it can do is never asked of it. This moves them
to where their users are, cuts them to what the game calls, and holds them to the rules of all other code *(user)*.

It stands on `proposal-general-parts.md`, whose names it uses: `openmw_add_library`, `libraries.txt`,
`components/testing`, and a file of source rules a part.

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
- **The library graph does not see Recast.** It comes with what `openmw-nav-tile` links, so a rule by include name keeps
  it out of the scene, the store and the navigator.
- **One format, several readers.** BC7's partitions stand in the encoder and in the decoder. BC1's four colours are
  worked out in rgbcx and again in `blockdecode.cpp`.
- **Base64 reads outside its table.** `Decode` indexes 256 entries by a signed `char`, so a byte past 127 in a settings
  file reads before the first. A character outside the alphabet is taken as a value.

## The final form

```
components/nav/
├── types
├── polygons      new, was Recast: triangles to voxels to polygons
├── graph         new, was Detour: a tile's layout, the tiles joined, the search
├── tile          one tile, by way of both
├── scene, store, corpus
├── mesh          the tiles round the player, over graph
├── navigator
└── debugdraw     takes in what it calls of DebugUtils

components/rtx/
├── blockcodec    new, was rgbcx: one block of BC1, BC3 or BC7, each way
└── image         files and chains, over blockcodec

components/misc/      murmurhash3.hpp, base64.hpp and base64.cpp
components/testing/   base64.hpp, the encoder, which tests alone call
```

```
types ←── tile ──→ polygons          blockcodec ←── image
           │                              ↑
           └─────→ graph ←── mesh    tablemakers' output
```

`debugdraw` reads `graph` as well. Each new folder is a library by `openmw_add_library`, so it enters `libraries.txt`,
`forkFolders()`, the formatting, `omw tidy` and the warnings with no line of its own.

- **Two libraries and not more files in `tile` and `mesh`.** The graph then holds what the rule by name held: the scene
  does not name `openmw-nav-polygons`, so including it fails `SourceTreeTest`. The rule
  `recastIsTheTilesAndTheMeshsAlone` goes from `nav/sourcerules.cpp`.
- **Named by what they do.** `recast` and `detour` tell a reader nothing, and `Nav::NavMesh` and `Nav::TileMesh` are
  taken, so Detour's mesh is a graph of tiles.
- **`blockcodec` stands under `components/rtx`**, since the ray tracer is its one user: the rule of the general parts.
  It names no `TextureFormat`; `image` picks the codec by format.

### `components/nav/polygons`

A file a stage, in the order they run:

| file | was | main type or call |
|---|---|---|
| `heightfield` | `rcHeightfield`, `rcAddSpan`, `copyspans` | `Heightfield` |
| `rasterize` | `RecastRasterization.cpp` | `rasterize` |
| `filters` | `RecastFilter.cpp` | `filterLowObstacles`, `filterLedges`, `filterLowCeilings` |
| `openfield` | `rcCompactHeightfield`, erosion | `OpenField`, `erode` |
| `regions` | `RecastRegion.cpp` | `cutRegions` |
| `contours` | `RecastContour.cpp` | `Contours`, `traceContours` |
| `polygonmesh` | `RecastMesh.cpp` | `PolygonMesh`, `buildPolygonMesh` |
| `heightdetail` | `RecastMeshDetail.cpp` | `HeightDetail`, `addHeightDetail` |

```cpp
namespace Nav {
/// Solid spans, a column a run from the bottom up.
class Heightfield {
public:
    Heightfield(const FieldShape& shape);
    void addSpan(std::int32_t column, std::int32_t row, const Span& span, std::int32_t climb);
};

/// The room over the solid ones, with each span's neighbours.
struct OpenField;

void rasterize(const GroundView& ground, std::int32_t climb, Heightfield& into);
Result<OpenField, BuildError> openSpans(const Heightfield& solid, const WalkerVoxels& walker);
void erode(OpenField& field, std::int32_t radius);
Result<void, BuildError> cutRegions(OpenField& field, const RegionSettings& settings);
Result<Contours, BuildError> traceContours(const OpenField& field, const ContourSettings& settings);
Result<PolygonMesh, BuildError> buildPolygonMesh(const Contours& contours, std::int32_t cornersMost);
Result<HeightDetail, BuildError> addHeightDetail(
    const PolygonMesh& mesh,
    const OpenField& field,
    const DetailSettings& settings
);
} // namespace Nav
```

- **A stage's result is its value.** `rcContext` goes, with its timers nobody reads, `RecastContext` and
  `BuildSettings::mMaxLogLevel`. `BuildError` moves here, and `RecastFailed` becomes the cases it hides: too many
  layers, regions, vertices or polygons. A warning, after which a tile is still made, is logged as `Debug::Verbose`: the
  game hides Recast's warnings today unless asked.
- **Memory is `std::vector`'s**, and running out of it an exception, as in the rest of a tile's build. The global
  allocator, its stack and its pointer arithmetic go, three headers of `tile`. `docs/navigator.md` found that a stack
  for all of Recast's memory saved nothing measurable; the stack there is today, for its short-lived memory, is measured
  before it goes. If it pays, it becomes scratch the caller hands in, never a global.

### `components/nav/graph`

| now | then |
|---|---|
| `dtNavMesh`, `dtMeshTile`, `dtPoly`, `dtLink` | `TileGraph`, `GraphTile`, `GraphPolygon`, `GraphLink` |
| `dtPolyRef`, `dtTileRef`, both `unsigned` | `PolygonRef`, `TileRef`, two types with a `None` |
| `dtCreateNavMeshData` | `writeGraphTile`, which fills a `Misc::ByteBuffer` |
| `dtNavMeshQuery`, `dtQueryFilter` | `GraphSearch`, `SearchFilter` |
| `dtStatus` | `std::optional`, or a result that says `mIsPartial` |

```cpp
namespace Nav {
class GraphSearch {
public:
    GraphSearch(const TileGraph& graph, std::int32_t nodesMost);

    std::optional<GraphPlace> findNearest(
        const osg::Vec3f& place,
        const osg::Vec3f& reach,
        const SearchFilter& filter
    ) const;
    PolygonPath findPath(
        const GraphPlace& from,
        const GraphPlace& to,
        const SearchFilter& filter,
        std::span<PolygonRef> into
    ) const;
    std::size_t findCorners(
        const GraphPlace& from,
        const GraphPlace& to,
        std::span<const PolygonRef> path,
        std::span<osg::Vec3f> into
    ) const;
    std::optional<osg::Vec3f> raycast(const GraphPlace& from, const osg::Vec3f& to, const SearchFilter& filter) const;
    std::optional<osg::Vec3f> findRandomNear(const GraphPlace& around, float radius, const SearchFilter& filter) const;
};
} // namespace Nav
```

- **Its layout is free to change.** The store keeps `TileMesh`, and Detour's bytes are made of it at each load, so the
  magic, the version and the byte swapping go.
- **`DebugUtils` ends in `debugdraw`.** `Nav::DebugDraw` is the only class behind `duDebugDraw`, so the interface goes.
  The arc, the circle and the slope's colours become its functions.

### `components/rtx/blockcodec`

```
bc1.hpp, bc1encode.cpp, bc1decode.cpp      colour, as BC1 and as the half of BC2 and BC3
blockalpha.hpp, .cpp                       BC2's and BC3's alpha, BC4 and BC5
bc7.hpp, bc7encode.cpp, bc7decode.cpp
bc7format.hpp                              partitions, weights and anchors, for both
```

```cpp
namespace Rtx {
/// Sixteen RGBA8 texels along rows from the top left.
using BlockTexels = std::array<std::uint8_t, 64>;

/// Whether a block may spell three colours and a hole, which is BC1's alone.
enum class Bc1Palette : std::uint8_t { FourColours, ThreeOrFour };

void encodeBc1(const BlockTexels& texels, Bc1Palette palette, std::span<std::byte, 8> into);
void encodeBlockAlpha(const BlockTexels& texels, std::span<std::byte, 8> into);

struct Bc7Search {
    Bc7Modes mModes = Bc7Modes::All;
    Bc7Error mError = Bc7Error::Colour; // luma and chroma, or each channel alike
};
void encodeBc7(const BlockTexels& texels, const Bc7Search& search, std::span<std::byte, 16> into);

void decodeBc1(std::span<const std::byte, 8> block, Bc1Palette palette, BlockTexels& into);
void decodeBc7(std::span<const std::byte, 16> block, BlockTexels& into);
} // namespace Rtx
```

- **One quality, the one the game encodes at.** The other 18 levels go, with their flags, the vendor approximations and
  black drawn as a hole. The table of likely orderings keeps the first 20 of its 128 columns, 39 KB of 248.
- **The tables are made by the build**, by `openmw_rtx_table` as the blue noise is, and are constant. `initEncoders` and
  both `init` calls go.
- **`decodeFourColours` is `decodeBc1` with `FourColours`.** `decodeBlocks` stays in `image`, as it takes a format.
- **`openmw-components` no longer links the encoder**; `openmw-rtx-image` names `openmw-rtx-blockcodec`.
- **BC4 and BC5 are rounded as BC3's alpha is.** rgbcx floors them, a step under what a card samples, which
  `docs/content.md` refused for BC3. This changes the levels made of a BC5 normal map, so it is a batch of its own and
  raises `ChainPass`'s version for normal maps: their chains are made once more.

### `components/misc`

```cpp
// murmurhash3.hpp, a header alone, as the SPIR-V tools hash and link nothing of the components
DigestWords murmurHash3(std::span<const std::byte> bytes, const DigestWords& seed);

// base64.hpp: none where a length or a character is not Base64's
std::optional<std::string> decodeBase64(std::string_view text);
```

- **Every hash stays what it is.** Content keys are made of it. `HashState` goes on taking a run in pieces of `INT_MAX`.
- **`Files::getHash` adds to a `HashState`**, the same chain it spells out today.
- **Base64 is written anew**, both ways, from [RFC 4648](https://www.rfc-editor.org/rfc/rfc4648), so no licence is owed
  for thirty lines.
- **These are upstream's files** *(user)*. An upstream change to either is a conflict, to be read and mostly dropped.
  Beside the moves it takes a few lines of `components/files/hash.cpp`, `components/settings/parser.cpp`,
  `components/CMakeLists.txt`, `apps/components_tests/CMakeLists.txt` and `extern/CMakeLists.txt`.

## What holds it

| | must stay the same | held by |
|---|---|---|
| polygons | every byte of every tile; `TileStore::sVersion` stays | `DetourNavigatorTileVersionTest`; the digest `omw release micro nav` prints over a corpus of the content's own tiles |
| graph | every answer | the navigator's tests; `omw release nav --against` |
| blockcodec | every block, but for the BC4 and BC5 batch | the digests in `RtxChainBuildTest` |
| hash | every digest | `HashStateTest`, against values recorded before the move |

Digests of paths the game never takes go with the paths: black as a hole, every ordering, and the odd BC7 weights.

Speed is held by `micro nav` and the chain bench, before and after each batch that changes more than names.

**Licences.** Recast's is zlib: each file keeps its notice and says that it was altered. Its text moves to
`files/licenses/recastnavigation.txt`, beside rgbcx's two, which stay. MurmurHash3 is in the public domain.

## Not moved

- **The input library (oics) and the video player.** OpenMW wrote or keeps them and still changes them, and the fork
  wants nothing new of either. oics comes when the controls are reworked.
- **osgQt**, which the editor alone uses, and **sol3**, 33,000 lines of templates with an upstream of their own.
- **FidelityFX's headers**, which are replaced whole by a later tag.

## Decisions this changes

- **`docs/build.md`, "Recast stands in `extern/`"**: replaced by the rule above. The cost grows: a later fix to Recast
  is read and written again by hand, as neither names nor files match.
- **`docs/content.md`, "Refused: an encoder of our own"**: the search stays Geldreich's and the code is ours. What stays
  refused is a new search.
- **`docs/navigator.md`**: Recast and Detour in its text and its diagrams become `polygons` and `graph`.

## Decide

- **Does the variable `OPENMW_RECAST_MAX_LOG_LEVEL` go?** It says how much of Recast's log the game shows, and
  `main.cpp`, the engine and `World` hand it down to the navigator. Once the stages log as the rest of the game does,
  nothing
  reads it. All of it is upstream's code, so it needs a yes.
  - *It goes (my pick).* A few lines in upstream's files, each a conflict only where upstream edits the same ones.
    `OPENMW_DEBUG_LEVEL` shows the messages.
  - *It stays*, and the navigator hands it to each stage, which then has a parameter for its log alone.

## Plan

Batches 1 to 3 of the general parts come first, as every new folder uses their names. So does what
`proposal-navmesh-resource.md` still does to Recast, its two open changes and the heights inside polygons, since they
are patches against files as their author has them.

Each batch builds and passes on its own.

1. **MurmurHash3 and Base64.** First a test that holds today's hashes as numbers. Tests for Base64: a character outside
   the alphabet, a byte past 127, padding in the middle.
2. **rgbcx cut down where it stands**: one level, no vendors, no black as a hole. The digests hold.
3. **`blockcodec`**: the move, the format's tables once, the tables made by the build, then the tree's style.
4. **BC4 and BC5 rounded.** Tests: a ramp of eight and one of six, by hand. The version of normal maps goes up.
5. **Recast's folder cut down where it stands**, with its asserts on outside release. A corpus and `omw nav` in the
   debug flavour then say whether any assert fires.
6. **`polygons`**: the files moved in one commit and changed in the next, so their history can be followed. Then
   `std::vector`, `Result` and the names.
7. **`graph`**, the same way, then `debugdraw`. `extern/recastnavigation` is gone.
8. **The documents**: the three above, `docs/architecture.md`, `AGENTS.md` with the rule for `extern/`,
   `.notes/UPSTREAM.md`, and this file deleted.

Batches 1 to 4 touch nothing of the navigator's. The gate runs once, after the last.

Clang-tidy counts some 3,000 findings in Recast's folder and 2,200 in rgbcx today. Cutting comes first in both, so that
nothing is mended that is about to go.
