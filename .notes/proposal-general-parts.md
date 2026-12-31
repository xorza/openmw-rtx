# Proposal: what outgrew the ray tracer gets a general name and home

Some parts were written for the ray tracer and now serve the whole fork. They still carry its name, and that has
already cost something. The navigator wrote its own byte readers rather than reach into `components/rtx`, and several
checks skip fork code because their folder lists are typed by hand.

**The rule: a part moves when it has a user outside the ray tracer, or when it repeats something general.** Being
usable elsewhere is not enough. Under that rule five things move.

## What is wrong

- **The library graph is the fork's, under the ray tracer's name.** `openmw_rtx_library` also declares the navigator's
  eight libraries, the sky's and DLSS's. The graph records `openmw-components` and the game besides.
- **Upstream's tests include the ray tracer's test support.** The allocation counter, the death test, the wait bound,
  the fake land and the DDS writer live in `apps/components_tests/rtx/support`. Tests of the navigator, the platform,
  the resource caches and the terrain use them as `Rtx::Testing::…`.
- **One byte format is written three times.** `ContentBytes` in `components/rtx/preprocess/passkit` puts values into a
  payload and takes them back, bounds checked. `tilestore.cpp` and `tilecorpus.cpp` each have a reader and a writer of
  their own that do the same.
- **"The fork's folders" is stated by hand in several places, and no two agree.**

  | list | leaves out |
  |---|---|
  | `docnames.FORK` | 444 of the fork's 2036 C++ files, the navigator and the sky among them |
  | `sForkCode` in `sourcetree.cpp` | the sky, DLSS, the platform, the crash catcher |
  | the include rule's and the CMake list rule's folders, same file | the content store, the platform, the crash catcher |
  | five equal `.clang-tidy` files | the navigator, the sky, the content store, the platform, DLSS, the crash catcher |

  Run over the files it leaves out, the doc-names check finds 7 citations of members that do not exist. One of them is
  about another project's type.
- **Two hashes repeat upstream's.** `Rtx::NameHash` and `RtxTool`'s `DetailHash` are `Misc::StringUtils::StringHash`.

## The final form

### The library graph

| now | then |
|---|---|
| `cmake/RtxLibraries.cmake` | `cmake/Libraries.cmake` |
| `openmw_rtx_library` | `openmw_add_library`, beside `openmw_add_benchmark` and `openmw_add_test` |
| `openmw_rtx_record_library` | `openmw_record_library` |
| `openmw_rtx_write_libraries`, `OPENMW_RTX_LIBRARY`, `OPENMW_RTX_LIBRARIES` | the same without `RTX` |
| `rtxlibraries.txt` | `libraries.txt` |

Targets keep their names: `openmw-rtx-scene` is the ray tracer's, `openmw-nav-tile` never said otherwise.

### The source rules

The reader of the tree knows no part, and each part brings its own rules:

```
apps/components_tests/
├── sourcetree/
│   ├── sourcetree.hpp, .cpp   SourceTree, LineRule, Library, readLibraries, forkFolders
│   └── rules.cpp              SourceTreeTest: includes, CMake lists, the preprocessor, vendors, deaths
├── rtx/sourcerules.cpp        RtxSourceRulesTest: handles, view scenes, shaders, the loader, the GPU binary's tests
└── nav/sourcerules.cpp        NavSourceRulesTest: physics, Recast, settings
```

The rule on Recast lasts until `proposal-own-libraries.md` makes it a library of the graph.

```cpp
// sourcetree.hpp, namespace TestingOpenMW
/// Every folder of the fork's own C++: the graph's but the game's, and what stands inside `openmw-components` or beside
/// the graph.
std::vector<std::filesystem::path> forkFolders();
```

- **`forkFolders` reads the graph**, so a new library is held from its first build. By name it adds only
  `contentstore`, `platform`, `crashcatcher` and `apps/rtxbuild`, which are no libraries of the graph.
- **Two findings come with the wider reach.** `heapposix.cpp` tests for glibc five times, and goes without: the fork
  builds on no other libc. `platform/gpu.hpp` names the vendors' PCI numbers and is allowed, as the platform's one
  place for them.
- **`everyHeaderOfTheForkIsPragmaOnce` is deleted.** `omw lint pragmas` holds it for every header of the tree.

In the driver, `docnames.FORK` goes and the check asks `fork_files()`, as `spellings.py` and `testing.py` do.

The five `.clang-tidy` files go too. For a source of `fork_files()`, `omw tidy` passes their one check on the command
line, `--checks=google-default-arguments`, which clang-tidy adds to the tree's, and a `--header-filter` of the folders
and headers that are the fork's alone. Tried on a small case: the fork's header is reported, and an upstream header with
the same fault neither shows nor fails the run. A search found no virtual with a default argument in the folders left
out.

### The test support

The shared helpers go to `components/testing` *(user)*, where upstream keeps those its test binaries share. The folder
becomes a library by `openmw_add_library`, of objects and out of `all`: an archive would drop `fallbackseed.cpp`, which
no test names. Its two headers leave `openmw-components`' list, and the root `CMakeLists.txt` takes one
`add_subdirectory` for it.

```
components/testing/            namespace TestingOpenMW, target openmw-testing
├── expecterror.hpp, util.hpp  as they are
├── allocations.hpp, .cpp      was rtx/support
├── bound.hpp
├── ddsfile.hpp
├── death.hpp
├── fakeland.hpp
├── fallbackseed.cpp
├── image.hpp                  which the fake land draws with
└── testplatform.hpp, testplatformposix.cpp, testplatformwin32.cpp
```

- **`TestingOpenMW` and not `Testing`**: inside `namespace Rtx`, `Testing::` finds `Rtx::Testing` first, and a name that
  is not there is an error.
- **What stays in `rtx/support`** builds a scene, a renderer or a device. Its target becomes `openmw-rtx-test-support`,
  which `openmw-tests` links too.
  `GuiInstance` stays although font and widget tests use it, since it runs MyGUI over the ray tracer's backend.
- **`Rtx::sAssertsOn` moves with `death.hpp`**, to `components/misc/asserts.hpp`.
- **`RTX_TESTS_DEATH_CHILD` becomes `OPENMW_TESTS_DEATH_CHILD`.**

### The bytes of a stored value

```cpp
// components/misc/valuebytes.hpp, in place of ContentBytes and of both of the navigator's readers and writers
namespace Misc {
/// Little-endian, with no padding, which the caller asserts of a struct.
template <class T> void putValue(ByteBuffer& into, const T& value);
template <class T> void putValues(ByteBuffer& into, std::span<const T> values);

/// The count in 32 bits, which it asserts to be enough, then the values.
template <class T> void putRun(ByteBuffer& into, std::span<const T> values);

/// Each reads off the front of `from` and moves past it, or answers false and leaves `from` as it was.
template <class T> bool takeValue(std::span<const std::byte>& from, T& value);
template <class T> bool takeValues(std::span<const std::byte>& from, std::uint64_t count, std::vector<T>& values);
template <class T> bool takeRun(std::span<const std::byte>& from, std::vector<T>& values);
bool takeBytes(std::span<const std::byte>& from, std::uint64_t count, std::span<const std::byte>& bytes);
} // namespace Misc
```

**Every file stays byte for byte what it is**, so no store is made again and no version goes up. `TileStore` counts in
64 bits and its keys and places share a count, which is why the count can be the caller's.

### The names alone

- `RTX_TEST_OUTPUT_DIR` holds every suite's times: `OPENMW_TEST_OUTPUT_DIR`.
- The `RtxPlatform…Test` suites and `RtxScreenWaitTest` lose the prefix, as the platform's other tests have none.
- `rtx/tests.cmake` lists 24 test files of the platform, the widgets, the fonts, the sky and others. They go to
  `apps/components_tests/CMakeLists.txt`, where the rest of those folders' tests are.
- `NameHash` and `DetailHash` are deleted for `StringHash`.

## Not moved

- **`rtx/containers`, `rtx/threads`, `NamedEnum` and the small helpers of `rtx/common`.** Nothing outside the ray tracer
  and its harness needs one today, but for the settings, which read `NamedEnum` for the ray tracer's own choices. The
  first outside user moves the one it needs.
- **The Vulkan device layer.** Its one user is the ray tracer.
- **The harness keeps the name `openmw-rtxtool`** *(user)*. It builds and walks the navigator's meshes too, but it
  starts the game with the ray tracer, and the name also reads as the tool of OpenMW RTX, the product.
- **The content store's `RTXC` and `RTXV` words.** They are the file format: another word refuses every stored entry.
- **`[RTX]`, `OPENMW_RTX_VERSION`, `rtx-v*`, OpenMW RTX.** The ray tracer's settings, and the product's name.

`AGENTS.md` gains the rule, under Conventions: **a part carries the ray tracer's name only while the ray tracer is its
one user**; the first user outside it moves it.

## Decisions

- **These lines of upstream's files change too** *(user)*. Each is a conflict only where upstream edits the same lines.
  Refused: a `tests.cmake` of the fork's own for the 24 test files, a second list for the same folders.

  | file | lines |
  |---|---|
  | `components/CMakeLists.txt`, `apps/openmw/CMakeLists.txt` | the graph's calls, which the fork added; the two test headers leave a list |
  | `CMakeLists.txt` | the test output's name, which the fork added; one `add_subdirectory` |
  | `apps/openmw_tests/CMakeLists.txt` | the test support's target |
  | `apps/components_tests/CMakeLists.txt` | the same, and the 24 test files |

## Plan

Each batch builds and passes on its own. The navigator's open work is in some of the same files, so it is committed
first.

1. **The graph.** The rename in CMake, `driver/libraries.py`, the tests and the documents: some 80 files, almost all
   one line.
2. **The test support**, `asserts.hpp`, and the renamed suites and output folder. About 120 files, mostly includes.
3. **The source rules**, split by part and reading the graph, with `heapposix.cpp` and the comments that cite
   `RtxSourceTreeTest`. Then the driver: doc-names over `fork_files()`, its stale citations mended, and the
   `.clang-tidy` files.
4. **The bytes.** First a test that holds today's bytes of each format: a chain, a source index, a place, an index and a
   corpus. Then the one reader and writer. The two hashes go here.
5. **The documents.** `docs/architecture.md` and `docs/build.md` say "the fork's libraries" where they say the ray
   tracer's, `AGENTS.md` gains its rule, `.notes/UPSTREAM.md` its lines, and this file is deleted.

The gate runs once, after the last. No batch changes what the game draws or stores.
