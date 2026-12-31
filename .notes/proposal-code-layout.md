# Proposal: code laid out by what it knows

Three changes that touch the same lines, so they are planned as one: `components/misc` goes, what is general in the ray
tracer's folders leaves them, and the fork's own maths moves from OSG's vectors to glm. No picture, path or file format
changes.

## What is wrong

1. **`misc` is a name for no subject, so it takes anything.** Of its 63 headers 29 are general. Fifteen know a
   subsystem (Lua, ESM, the virtual file system, Qt), fifteen serve one owner, and four are dead. Renamed to `common`
   as it stands, it would be the same folder.
2. **Nothing holds what `misc` reaches.** `SourceTreeTest` skips an include whose folder is no library's
   (`sourcetree/rules.cpp`, `to == nullptr`). So `rtx/common`, `rtxvulkan/spirv`, `openmw-platform-io` and the crash
   notes, which stand below `openmw-components`, include from it unnoticed.
3. **A part is named by who uses it, not by what it knows** (`docs/architecture.md`, "A part carries the ray tracer's
   name only while the ray tracer is its one user"). A container that knows nothing of rays is `Rtx::` until somebody
   else needs it, and that somebody writes a copy instead: `nav/graph/graphsearch.cpp` repeats `rtx/common/finite.hpp`,
   and three files spell a digest as hex. The rule is broken already: the launcher, the settings and MyGUI's backend
   all include from `rtx`.
4. **`openmw-components` is one library where it is two things**: a base (files, log, platform, virtual file system) and
   the content loader (ESM, NIF, scene graph, Lua). A library that wants the log gets the scene graph too. Of the 40
   fork libraries that name it, 18 include only from the base, every one of the Vulkan backend's among them.
5. **The core keeps a scene-graph library for its vectors.** Upstream is moving to glm part by part, so each merge adds
   conversions, and a header shared with GLSL has to write `v[0]` where a shader writes `v.x`.

## The rule

> **A part is named by what it knows.** It carries the ray tracer's name when it names a ray, the traced scene, the
> renderer's frame or its shaders. What names none of these lives with its subject. Where the subject has no folder and
> a second user is not plausible, it stays beside its one user.

It replaces the rule by use in `docs/architecture.md` and `AGENTS.md`. A use changes with every new caller; what a part
knows changes only when the part does.

## Target: the layers

Each names only what stands below it.

```
programs              openmw, launcher, wizard, rtxtool, rtxbuild
the game              openmw-lib, mwrender/rtx/*
backends              rtxvulkan/*, myguirtx
the ray tracer        rtx/*
systems               nav/*, sky, contentstore
the content loader    openmw-components: esm*, nif*, bsa, resource, sceneutil, sdlutil, settings, lua, startup, …
the base              vfs              -> files, loadinglistener, platform
                      crashcatcher     -> files, crashcatcher/notes, platform
                      files            -> fallback, platform
                      fallback         -> debug
                      loadinglistener  -> threads
vocabulary            pixels           -> crashcatcher
                      upscaling, framing, measures, version
the system            threads, crashcatcher/notes -> platform
                      platform, debug (the log)
general               common/*         -> the standard library; glm in common/math
```

`contentstore` reaches the base and not the content loader. The settings stay with the content loader: no library asks
for them alone, and there they may name `sdlutil` and be named by it.

## Target: `components/common`

A folder of libraries and no library itself: nothing stands directly in it. One flat namespace, `Common`.

```
components/common/
  language/     what C++20 lacks: result, cstringview, notnullptr, asserts, nouniqueaddress, namedenum, stepped
  bytes/        bytebuffer, valuebytes, endianness, align, mebibytes
  hash/         digestwords (with its spelling as hex), hashstate, murmurhash3, hashcombine
  text/         algorithm, lower, conversion, format, messageformatparser, utf8stream
  time/         clock
  random/       rng
  containers/   rowindex, rowspan, rowvector, slots, runs, steadymap, leasedpool, bufferpool, scratch, retiring,
                emptying, classanswers, letgo, maproom, menu
  math/         math, mathutil, halffloat (with float16), glmcompare, glmio, finite, aabb, transform
```

- **`common` names nothing outside itself but the standard library, and glm in `math`.** `openmw_add_library` refuses
  a library under `components/common/` that depends on one elsewhere or links anything but glm, so it cannot become
  `misc` again. Chromium asks "demonstrated wide
  applicability" of its [`base`](https://chromium.googlesource.com/chromium/src/+/main/base/README.md), and nothing
  under Abseil's [`base`](https://github.com/abseil/abseil-cpp) depends on anything but the standard library.
- **The folder says the concern, the namespace does not.** Go's
  [advice](https://go.dev/blog/package-names) against packages named `util`, `common` or `misc` is that the name says
  nothing and the dependencies pile up. The include line says the concern here and the rule above holds the
  dependencies. Abseil does the same: `absl/strings/…`, `absl::StrCat`. Refused: a namespace a concern, longer at
  1,271 call sites and no clearer.
- **What needs threads is not in `common`**, as it asks the system for them: `components/threads`, namespace `Threads`,
  over `platform`: guarded, monitor, job, jobprogress, parallel, ownedby.

| Today | After |
|---|---|
| `<components/misc/strings/algorithm.hpp>`, `Misc::StringUtils::CiComp` | `<components/common/text/algorithm.hpp>`, `Common::CiComp` |
| `Misc::Rng::rollDice(100, prng)` | `Common::Rng::rollDice(100, prng)` |
| `Misc::Result<T, E>` | `Common::Result<T, E>` |
| `Rtx::SteadyMap` | `Common::SteadyMap` |
| `Misc::ScopeGuarded<T>` | `Threads::ScopeGuarded<T>` |

## Target: where the rest of `misc` goes

| Header | Goes to |
|---|---|
| constants, worldposition | `measures`: the game world's units, its cells' sizes and a place in it |
| coordinateconverter, concepts | `esm` |
| resourcehelpers | `resource` |
| convert | `convert`, whole, namespace `Convert` |
| color, finitevalues | `lua` |
| osguservalues | `sceneutil` |
| pathhelpers | `files`; a caller that holds a `VFS::Path::NormalizedView` uses its own `extension()` |
| windows, timeconvert | `platform` |
| framestats | `debug` |
| presentation, display | `framing`: where a frame stands in a window |
| scalableicon | `qtutil` |
| base64 | `settings`, its one user |
| compression | `nav/store`, its one user |
| frameclock | `mwrender`, as `loopclock.hpp`, the name of its class |
| barrier, budgetmeasurement | `mwphysics` |
| objectpool, thread | `mwsound` |
| timer, pathgridutils | `mwmechanics` |
| tuplehelpers, tuplemeta | `mwworld` |
| frameratelimiter; helpviewer | `mwgui`; `apps/launcher` |
| algorithm, hash | dissolved into their few callers, but `hashCombine` |
| strongtypedef, typetraits, progressreporter | deleted: no user |
| utf8qtextstream | deleted: UTF-8 is `QTextStream`'s default in Qt 6 |

Each takes the namespace of its new folder: `Misc::WorldPosition` is `Measures::WorldPosition`. `Constants` keeps the
one it has. `measures` is a library and no part of `esm`, as the core and the backend read it and name no `esm`.

A header moves whole wherever upstream still edits it. A split file is the one thing a merge cannot follow, so `convert`
keeps its OSG, Bullet and glm halves together until upstream has emptied one.

## Target: what leaves `rtx`

| Part | Goes to | Because |
|---|---|---|
| `containers/`, but for `slotledger`, `HeldRows` and `pointhash` | `common/containers` | they know nothing |
| `common/`: align, clock, finite, halffloat, letgo, maproom, mebibytes, `RowIndex` | `common/*` | the same; the scene's row tags stay |
| `threads/`, `options/namedenum`, `options/menu` | `threads`, `common/*` | the same |
| `options/upscale`: the choice, the mode, their names and menus | `components/upscaling` | the settings, the launcher and the window name them; the rest goes to `rtx/frame` |
| `blockcodec/`; `image/`: textureformat, blockdecode, alpharange, texturewrap | `components/pixels` | they know how texels are stored |
| `world/weather`, `enum Moon` | `components/sky` | both renderers' sky is there |
| `prepare/filestamps`; `passkit/`: stampedrecords, contentcodec | `contentstore` | `Rtx::FileStamp` is `ContentStore::VfsStamp` with its key cut to a word |
| `common/cardaddress` | `Platform::Gpu` | beside its `Vendor`, which it repeats as a number |
| `common/error`: `withNote`, `InputError` | `crashcatcher/notes` | the settings throw it |

`texels` and `alphaimage` stay in `rtx/image`, as they read the renderer's `TextureData`. The library is `pixels` and
not `image`, as the backend has a class `Image`, which would hide a namespace of that name.

What stays gets a name that says it:

- **`rtx/common` becomes `rtx/base`**: errors, hold tiers, the device's epoch, the shader set, the frame's extents. Two
  folders named `common` would have to be told apart at each include.
- **`rtx/gui`** is a library of its own: `GuiRenderer` and `GuiSlot`. MyGUI's backend then names no scene.
- **`slotledger` goes to `rtx/residency`, `HeldRows` to `rtx/scene`, `pointhash` beside `preprocess/shape`**, each to
  its one subject. `rtx/options`, `rtx/threads` and `rtx/containers` are gone.
- **The backend's namespace becomes `RtxVulkan`**, as `MyGUIRtx` is MyGUI's. Core and backend are both `Rtx` in all 447
  of the backend's files and tests, so a reader cannot tell the API-neutral side from Vulkan's, the boundary the project
  cares about most.

`rtxvulkan` is no general Vulkan layer and stays: `device/` knows the renderer's zones and memory report. So do
`mwrender/rtx` and `rtxtool`.

### The cuts that keep it free of cycles

Moved as they stand, these files would close cycles. Each is cut before anything moves:

```cpp
// components/common/language/namedenum.hpp: knows no error.
constexpr std::optional<Enum> NamedEnum::named(std::string_view spelling) const;

// In the crash notes' library.
namespace Crash {
std::string withNote(std::string_view what);
class InputError : public std::runtime_error { /* as Rtx::InputError */ };

/// The value `spelling` names, or an `InputError` that lists every spelling `names` takes.
template <class Enum, std::size_t N>
Enum require(const Common::NamedEnum<Enum, N>& names, std::string_view spelling, std::string_view what);
}

// components/pixels/textureformat.hpp: all it asks of the renderer's `TextureEncoding`, which answers with one.
enum class Transfer : std::uint8_t { Srgb, Linear };
constexpr TextureFormat bc7FormatOf(Transfer transfer);
TextureFormat readFormat(const osg::Image& image, Transfer transfer);
```

- `HeldRows` leaves `slots.hpp`, which then no longer knows `HoldTier`.
- `carriesHeight` leaves `textureformat` for `rtx/image`: it asks about a normal map, and was the format's one reason to
  include from `sceneutil`.
- The preparation's manifest goes on adding the first word of a file's key to its digest, so what is stored stands.
- The settings hold their own greatest count of bounce rays, which a `static_assert` in the core holds equal to
  `MAX_BOUNCE_RAYS`. That constant is the shaders', and was the settings' one reason to include a shader header.

## Target: the base as libraries

Few lines tie the base to the content loader. Cut, each of its folders is a library that names what it includes:

- **`platform` and `debug` take a path as text from `common/text`**, in place of `files/conversion`, five lines.
  `platform` is then one library, and `openmw-platform-io` ends.
- **`debug` keeps the log.** `debugging.*`, which installs the crash catcher, becomes `components/startup`, and
  `debugdraw.*` and `gldebug.*`, which are OSG's, go to `sceneutil`.
- **`vfs` stops knowing archives**: `bsaarchive.hpp` and `registerarchives.*` go to `bsa`.
- **What Qt needs of the base stands in `components/qtutil`**: `files/qtconversion`, `files/qtconfigpath`,
  `vfs/qtconversion`, `l10n/qttranslations`, `platform/application` and the icons. They are compiled into the Qt library
  from other libraries' folders today, which a library a folder does not allow.
- **`contentstore` is a library today** in all but its declaration.
- **`rtx/image` names the content loader privately**: its sources alone read `resource`, so what stands on it is not
  handed the scene graph.
- **`OPENMW_RTX_VALIDATION_BY_DEFAULT` is defined by `rtx/renderer`**, its one reader, and no longer by
  `openmw-components`.

This turns over "`contentstore` and `platform` stay in it" in `docs/architecture.md`, which held that no edge was cut
for the price. The 18 libraries can now include nothing of the content loader, and the price is about 50 lines, some 35
of them in upstream's files.

**The graph's check stops skipping.** An include from a folder with no library counts as one from `openmw-components`,
and `openmw_add_library` takes `UPSTREAM` for a folder that is upstream's, so that the fork's source rules do not claim
it. `sPartsOfComponents` empties and goes.

## Target: glm

**`glm::vec3` by its own name, as upstream writes it.** Aliases stay only in `Rtx::Shaders`, where GLSL needs them.
Refused: staying on OSG, where conversions grow with each merge; vector types of our own, a third vocabulary.

- **The line runs where a graph library hands to the core.** `environment`, `view`, `mirror/*`, `nav/debugdraw` and
  `mwrender/rtx` read OSG's graph and convert on the way out. Every other library loses OSG's maths. `rtx/image`,
  `rtx/scene` and those above it keep `osg::Image`, which is a question of its own.
- **The seam stays OSG's**: upstream's files fill `SceneFrame`.
- **Shared headers take glm's types**, so `v.x` reads the same in both languages. Size and alignment are asserted, so
  that glm's aligned types can never slip in.

```cpp
namespace Common {
/// Empty as it is made: its least corner past its greatest.
template <class T>
struct Aabb {
    glm::vec<3, T> mMin{ std::numeric_limits<T>::max() };
    glm::vec<3, T> mMax{ std::numeric_limits<T>::lowest() };

    bool isEmpty() const;
    void expandBy(const glm::vec<3, T>& point);
    void expandBy(const Aabb& other);
    glm::vec<3, T> corner(std::uint32_t index) const;
    glm::vec<3, T> center() const;
};

/// Summed left to right, as OSG does: glm's own product sums in pairs and rounds otherwise.
template <class T>
glm::vec<3, T> transformPoint(const glm::mat<4, 4, T>& matrix, const glm::vec<3, T>& point);

}

namespace Convert {
/// An array of the graph's read in place. The one cast between the two, with its asserts and its reason.
std::span<const glm::vec3> asGlm(std::span<const osg::Vec3f> points);
}
```

The core inverts a matrix at three sites (`camera.cpp`, `instancerecord.cpp`), and takes glm's own `affineInverse`
there. It rounds otherwise than OSG's, so it goes in first and alone, judged by the pictures. `basisOf` still answers
nothing for a view of no inverse, by its determinant, and the motion of a part shrunk to nought is still held by
`isFinite`. Refused: a port of OSG's inverse, kept for its last digits.

### What compiles and is wrong

| OSG | The same text in glm | Production sites |
|---|---|---|
| `v.length()` | the count of components, 3 | 58 |
| `a * b` for matrices | the other order | 9 |
| `a * b` for vectors, the result used as a scale | a product by component | 1, `fogbuilder.cpp:97` |
| `osg::Quat(angle, axis)` | a scalar and a vector part | 4, all in `moon.cpp` |
| `v.normalize()` of nought | not a number, where OSG leaves nought | 17 to read |

- **`length()` is refused for good** by a query check of clang-tidy's
  ([`CustomChecks`](https://clang.llvm.org/extra/clang-tidy/QueryBasedCustomChecks.html)). Tried on a file with four
  uses: it names both wrong calls and neither right one. It needs `--experimental-custom-checks`, so a new clang-tidy
  may ask for the query to be written again. Refused: deleting glm's `operator*` for two vectors, which glm's own `dot`
  and `normalize` use.
- **The rewrite is driven by the syntax tree**, as text cannot tell a dot product from a scale. Matrices, inverses,
  quaternions and the edges are written by hand.
- **Results stay bit for bit** but for those inverses and, as expected, the moons' last digits. Each batch proves it
  against the build before it, so no stored version is raised.

## Merging upstream

`omw upstream-merge` already lays both of upstream's sides out in the fork's spelling before git compares them, so a
rename made there is no conflict. One table in the driver, `driver/renames.py`, gives:

- **the path** a moved file has now, so git need not guess it from likeness;
- **the include** that names it;
- **the symbol**, one at a time: `Misc::ByteBuffer` and `Misc::Color` part ways, and `Compiler::Misc` is no part of it.

**A `Misc::` name or header the table does not hold is merged as it stands and listed beside the conflicts**, for the
merge's agent to give a home and a row. `omw lint names` refuses `components/misc` and `Misc::` in the tree, so one that
was missed fails the pull request. Refused: a merge that stops, as one new helper of upstream's would hold up every
daily merge.

`fork_files` reads the table too, so a moved header stays upstream's to the lints. The cost left is the text inside
comments, which goes stale, and any header that was split.

Without the table, about four of upstream's commits a week touch a renamed line.

## Plan

Moves and renames are batches of their own, text otherwise verbatim. Each ends with the tests and the graph's checks
green. **[U]** changes upstream's files, as the user agreed (Decisions), and gets an entry in `.notes/UPSTREAM.md`.

**Layout**

1. **The cuts**, with nothing moved: `HeldRows`, `require`, `InputError`, `Transfer`, `carriesHeight`, `GuiSlot`, the
   file stamp, the settings' own constant. One home for each copy: the hex spelling, the milliseconds, the mebibytes.
2. **`common` from the fork's own parts**: its misc headers and the general ones of `rtx`, and the rule in
   `openmw_add_library`. `finite` reads OSG's vectors, so it follows in batch 11.
3. **[U] The rename table, and upstream's general headers into `common`.** `./omw upstream-diff --stat` before and
   after: no upstream file may differ by more than it did. First, in a batch of their own, go what ties three of them
   to a library: the one OSG overload in each of `math` and `mathutil`, seven callers, and `format`'s assert on a
   MyGUI string.
4. **[U] `platform` whole**, with `windows` and `timeconvert`, and `qtutil`, which takes its Qt part. Then `threads`,
   `crashcatcher/notes`, `measures` and `framing`.
5. **[U] The rest of `misc` to its owners**, and the dead deleted, each upstream file of them listed in
   `.github/kept-deleted.txt`. `misc` is gone, and the lint that keeps it so comes in.
6. **[U] The base as libraries**: `debug`, `fallback`, `files`, `loadinglistener`, `vfs`, `crashcatcher`, `version`,
   and `startup`. The 18 libraries name what they include in place of `openmw-components`, and OSG itself
   where they read its vectors. Then the check stops skipping: sooner, it would name what batches 4 to 6 mend.
7. **Out of `rtx`**: `upscaling`, `pixels`, `rtx/gui`, and the moves to `sky`, `contentstore` and `Platform::Gpu`.
8. **Names**: `rtx/base`, `RtxVulkan`.

**glm**, after the layout, as both touch the same lines:

9. **The helpers**, each held to OSG's answer with `EXPECT_EQ`, and the clang-tidy check. Then, alone, `affineInverse`
   at its three sites: `shot --against` over every view.
10. **The navigator inside** (41 files). Its public signatures wait for upstream's own move of them, which is open
    ([!5939](https://gitlab.com/OpenMW/openmw/-/merge_requests/5939)). Proof: `./omw micro nav --against` and
    `./omw release nav --against`.
11. **The shared headers, the core, the sky and the backend at once** (108 files, and 68 of tests): `Shaders::vec3`
    stands inside the scene's rows and the backend's uploads, so no smaller part compiles. Proof: `bench --against` over
    one walk, which hashes each frame and each part of the scene, `shot --against` and `kernels --against`.
12. **The graph's readers and the game's side** (82 files), the same proof.
13. **The harness** (34 files).
14. **[U] `WorldPosition` over `glm::dvec3`.** 33 of upstream's files name it, and 24 hand it an OSG vector or take one.
    Upstream's own move of gameplay code ([!5959](https://gitlab.com/OpenMW/openmw/-/merge_requests/5959), open) touches
    seven of the 33. What it has merged by then is taken as it stands.

Each batch corrects the documents that name what it moves. When all of it lands: the rule, the layers and the base's
decision go to `docs/architecture.md`, the rename table to `docs/build.md`, the conversion line to `AGENTS.md`, and the
three lines in `.notes/todo.md` go.

## Not known yet

- **Whether the final graph has no cycle, taken as a whole.** Every include that leaves a folder of the base was read,
  and with the cuts each points down. The moves out of `rtx` were read part by part and not together. CMake refuses a
  cycle at the batch that would close it.
- **Whether GCC 16 still fails on `T{}` over an array of `vec3`** (`shaders/portable.h`) once that type is glm's.
  Batch 11 answers it.

## Decisions

- **The rename reaches upstream's files** *(user)*: 46 headers, and 1,934 lines over 408 files, carried through each
  merge by the table. Refused: the fork's own part alone, which leaves `misc` beside `common`, with strings in one and
  bytes in the other.
- **The base becomes libraries** *(user)*, for some 35 lines in upstream's files. Refused: `openmw-components` whole,
  where a library that wants the log gets the scene graph.
- **The backend's namespace is `RtxVulkan`** *(user)*, in one mechanical batch over its 447 files, tests with them.
  Refused: `Rtx` for both, where the folder alone tells them apart.
- **`WorldPosition` moves to glm in this plan's last batch** *(user)*, so the core ends with none of OSG's vectors.
  Refused: waiting for upstream's own move, which has no date, with about 43 conversions in the core until then.
- **The settings, `bsa` and SDL stay in `openmw-components`.** No library needs one of them without the content loader,
  so parting them would cut includes and free nobody.
- **A place in the world is no general thing**: `WorldPosition` goes to `measures` with the first moves and not to
  `common`. Four of the 18 libraries read it, and would else be tied to `openmw-components` until the last batch.
