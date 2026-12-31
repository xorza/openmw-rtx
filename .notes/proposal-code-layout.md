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
   fork libraries that name it, 18 include only from the base, the whole Vulkan backend among them.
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
programs                     openmw, launcher, wizard, rtxtool, rtxbuild
the game                     openmw-lib, mwrender/rtx/*
backends                     rtxvulkan/*, myguirtx
the ray tracer's core        rtx/*
systems                      nav/*, sky, image, contentstore
the content loader           openmw-components: esm*, nif*, resource, sceneutil, shader, lua, terrain, convert, …
settings                     settings            -> upscaling, nav/types
the base                     vfs, bsa            -> files, toutf8, loadinglistener
                             crashcatcher        -> debug, files
                             files, fallback     -> debug
                             debug (the log)     -> platform
                             threads, crashcatcher/notes -> platform
                             platform            -> common/*
vocabulary                   upscaling, video    -> common/*
general                      common/*            -> the standard library; glm in common/math
```

Today everything from `settings` down to `platform` is inside `openmw-components`, but for the notes and a part of
`platform`.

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
  math/         math, mathutil, halffloat (with float16), glmcompare, glmio,
                finite, aabb, transform, worldposition
```

- **`common` names nothing of the project outside itself.** `openmw_add_library` refuses a library under
  `components/common/` that depends on one elsewhere, so it cannot become `misc` again. Chromium asks "demonstrated wide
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
| constants, coordinateconverter, concepts | `esm` |
| resourcehelpers | `resource` |
| convert | `convert`, whole, namespace `Convert` |
| color, finitevalues | `lua` |
| osguservalues | `sceneutil` |
| pathhelpers | `files`; a caller that holds a `VFS::Path::NormalizedView` uses its own `extension()` |
| windows, timeconvert | `platform` |
| framestats | `debug` |
| presentation, display | `video`, namespace `Video` |
| scalableicon | `graphite`, in the Qt library |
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

A header moves whole wherever upstream still edits it. A split file is the one thing a merge cannot follow, so `convert`
keeps its OSG, Bullet and glm halves together until upstream has emptied one.

## Target: what leaves `rtx`

| Part | Goes to | Because |
|---|---|---|
| `containers/`, but for `slotledger`, `HeldRows` and `pointhash` | `common/containers` | they know nothing |
| `common/`: align, clock, finite, halffloat, letgo, maproom, mebibytes, `RowIndex` | `common/*` | the same; the scene's row tags stay |
| `threads/`, `options/namedenum`, `options/menu` | `threads`, `common/*` | the same |
| `options/upscale`: the choice, the mode, their names and menus | `components/upscaling` | the settings, the launcher and the window name them |
| `blockcodec/`; `image/`: textureformat, blockdecode, texels, alphaimage, alpharange, texturewrap | `components/image` | they know file formats |
| `world/weather`, `enum Moon` | `components/sky` | both renderers' sky is there |
| `prepare/filestamps`; `passkit/`: stampedrecords, contentcodec | `contentstore` | `Rtx::FileStamp` is `ContentStore::VfsStamp` over again |
| `common/cardaddress` | `Platform::Gpu` | beside its `Vendor`, which it repeats as a number |
| `common/error`: `withNote`, `InputError` | `crashcatcher/notes` | the settings throw it |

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

Moved as they stand, these files would close two cycles. Each is cut before anything moves:

```cpp
// components/common/language/namedenum.hpp: knows no error.
constexpr std::optional<Enum> NamedEnum::named(std::string_view spelling) const;

// components/crashcatcher/notes/inputerror.hpp
namespace Crash {
std::string withNote(std::string_view what);
class InputError : public std::runtime_error { /* as Rtx::InputError */ };

/// The value `spelling` names, or an `InputError` that lists every spelling `names` takes.
template <class Enum, std::size_t N>
Enum require(const Common::NamedEnum<Enum, N>& names, std::string_view spelling, std::string_view what);
}

// components/image/textureformat.hpp: takes what it needs in place of the renderer's `TextureEncoding`.
enum class TexelMeaning { Colour, Data };
```

- `HeldRows` leaves `slots.hpp`, which then no longer knows `HoldTier`.
- The settings hold their own greatest count of bounce rays, which a `static_assert` in the core holds equal to
  `MAX_BOUNCE_RAYS`. That constant is the shaders', and was the settings' one reason to include a shader header.

## Target: the base as libraries

Few lines tie the base to the content loader. Cut, each folder is a library that names what it includes:

- **`platform` and `debug` take a path as text from `common/text`**, in place of `files/conversion`, five lines.
  `platform` is then one library: `openmw-platform-io` ends, and `application.cpp`, which is Qt's, joins the Qt library.
- **`debug` keeps the log.** `debugging.*`, which installs the crash catcher, becomes `components/startup`, and
  `debugdraw.*` goes to `sceneutil`.
- **`vfs` stops knowing archives**: `bsaarchive.hpp` and `registerarchives.*` go to `bsa`.
- **`windowmode.hpp` goes to `sdlutil`**, beside `vsyncmode.hpp`, so SDL no longer asks the settings.
- **`contentstore` is a library today** in all but its declaration.

This turns over "`contentstore` and `platform` stay in it" in `docs/architecture.md`, which held that no edge was cut
for the price. Eighteen libraries now stop reaching the scene graph, and the price is about 50 lines, 33 of them in
upstream's files.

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

/// OSG's inverse of an affine matrix, bit for bit.
template <class T>
std::optional<glm::mat<4, 4, T>> affineInverse(const glm::mat<4, 4, T>& matrix);
}

namespace Convert {
/// An array of the graph's read in place. The one cast between the two, with its asserts and its reason.
std::span<const glm::vec3> asGlm(std::span<const osg::Vec3f> points);
}
```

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
- **Results stay bit for bit** but, as expected, for the moons' last digits. Each batch proves it against the build
  before it, so no stored version is raised.

## Merging upstream

`omw upstream-merge` already lays both of upstream's sides out in the fork's spelling before git compares them, so a
rename made there is no conflict. One table in the driver, `driver/renames.py`, gives:

- **the path** a moved file has now, so git need not guess it from likeness;
- **the include** that names it;
- **the symbol**, one at a time: `Misc::ByteBuffer` and `Misc::Color` part ways, and `Compiler::Misc` is no part of it.

A `Misc::` name the table does not hold stops the merge with its spelling, so a new helper of upstream's gets a home
from a person. `fork_files` reads the table too, so a moved header stays upstream's to the lints. The cost left is the
text inside comments, which goes stale, and any header that was split.

Without the table, about four of upstream's commits a week touch a renamed line.

## Plan

Moves and renames are batches of their own, text otherwise verbatim. Each ends with the tests and the graph's checks
green. **[U]** changes upstream's files, as the user agreed (Decisions), and gets an entry in `.notes/UPSTREAM.md`.
Batch 14 was not part of that and waits for a yes of its own.

**Layout**

1. **The cuts**, with nothing moved: `HeldRows`, `require`, `InputError`, `TexelMeaning`, `GuiSlot`, the settings' own
   constant. One home for each copy: the hex spelling, the milliseconds, the mebibytes.
2. **`common` from the fork's own parts**: its misc headers and the general ones of `rtx`. The rule in
   `openmw_add_library`, and the check that no longer skips. `finite` reads OSG's vectors, so it follows in batch 11.
3. **[U] The rename table, and upstream's general headers into `common`.** `./omw upstream-diff --stat` before and
   after: no upstream file may differ by more than it did. First, in a batch of their own, go what ties three of them
   to a library: the one OSG overload in each of `math` and `mathutil`, seven callers, and `format`'s assert on a
   MyGUI string.
4. **[U] The rest of `misc` to its owners**, the dead deleted. `worldposition` alone stays until batch 14.
5. **[U] `platform` whole, and `threads`.**
6. **[U] The base as libraries**: `debug`, `startup`, `files`, `crashcatcher`, `bsa`, `vfs`, `settings`. Then each of
   the 18 libraries names what it includes in place of `openmw-components`.
7. **Out of `rtx`**: `upscaling`, `image`, `rtx/gui`, and the moves to `sky`, `contentstore` and `Platform::Gpu`.
8. **Names**: `rtx/base`, `RtxVulkan`.

**glm**, after the layout, as both touch the same lines:

9. **The helpers**, each held to OSG's answer with `EXPECT_EQ`, and the clang-tidy check.
10. **The navigator inside** (41 files). Its public signatures wait for upstream's own move of them. Proof:
    `./omw micro nav --against` and `./omw release nav --against`.
11. **The shared headers, the core, the sky and the backend at once** (108 files, and 68 of tests): `Shaders::vec3`
    stands inside the scene's rows and the backend's uploads, so no smaller part compiles. Proof: `bench --against` over
    one walk, which hashes each frame and each part of the scene, `shot --against` and `kernels --against`.
12. **The graph's readers and the game's side** (82 files), the same proof.
13. **The harness** (34 files).
14. **[U] `WorldPosition` over `glm::dvec3`**, into `common/math`, and `misc` is gone. It reaches 24 of upstream's
    files, so it comes last, or with upstream's own move of `mwworld` if that lands first.

When it lands: the rule, the layers and the base's decision go to `docs/architecture.md`, the rename table to
`docs/build.md`, the conversion line to `AGENTS.md`, and the three lines in `.notes/todo.md` go.

## Not known yet

- **Whether the final graph has no cycle, taken as a whole.** The moves out of `rtx` were tried together on the include
  graph; the base's cuts were read one by one. CMake refuses a cycle at the batch that would close it.
- **Whether OSG's inverse and quaternions give the same bits** once ported. Batch 9 answers it.
- **Whether GCC 16 still fails on `T{}` over an array of `vec3`** (`shaders/portable.h`) once that type is glm's.
  Batch 11 answers it.

## Decisions

- **The rename reaches upstream's files** *(user)*: 46 headers, and 1,934 lines over 408 files, carried through each
  merge by the table. Refused: the fork's own part alone, which leaves `misc` beside `common`, with strings in one and
  bytes in the other.
- **The base becomes libraries** *(user)*, for about 33 lines in upstream's files. Refused: `openmw-components` whole,
  where a library that wants the log gets the scene graph.
- **The backend's namespace is `RtxVulkan`** *(user)*, in one mechanical batch over its 447 files, tests with them.
  Refused: `Rtx` for both, where the folder alone tells them apart.
