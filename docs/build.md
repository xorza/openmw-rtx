# The build

How the tree is configured, built, formatted and shipped, as decisions; *(user)* marks one the user made. The CMake
files, `CMakePresets.json` and `driver` hold how; `.notes/UPSTREAM.md` holds what changed of upstream's.

## CMake

- **Targets own every setting**; no directory-scope command anywhere. Refused: directory scope, whose reach followed the
  order folders were added in ([Effective Modern
  CMake](https://gist.github.com/mbinna/c61dbb39bca0e4fb7d1f73b0d66a4fd1/)).
- **Two interface targets for what every target compiles with**: `openmw-system` for all of them, and `openmw-checks`,
  the warnings, for the tree's own alone.
- **A found package is a target** that carries its links and definitions. Refused: `${…_LIBRARIES}` at each use.
- **Sources by name.** Refused: globs, `CONFIGURE_DEPENDS` included ([CMake
  Discourse](https://discourse.cmake.org/t/is-glob-still-considered-harmful-with-configure-depends/808)); a unity build,
  where a file sees another's includes.
- **A library a folder**, but for the content loader, `openmw-components`, whose folders include each other in one cycle
  (`docs/architecture.md`, "The base is libraries, and the content loader is one").
- **CMake's own names and switches before the tree's**, and never `CMAKE_BUILD_TYPE` in an `if`; `OPENMW_SANITIZER` is
  the one cache entry of the tree's. Refused: `CACHE INTERNAL`; a switch per program.
- **Third-party code in one file**, `cmake/Dependencies.cmake`: the vcpkg set's packages, and what is compiled from a
  pinned archive with the tree's flags and sanitizer, as ThreadSanitizer sees a lock only in code it instrumented.
  Refused: `FIND_PACKAGE_ARGS`, which took a desk's own versions.
- **`extern/` holds what the fork takes as it is.** A library the fork has to change for its own ends becomes its own
  code *(user)*, beside the one part that uses it, or in `components/common` where it is general: cut to what is called,
  and held to the tree's warnings, lints, asserts and tests like any other. Recast, Detour, rgbcx, MurmurHash3 and
  Base64 went that way. The cost: a later fix of theirs is read and written again by hand, as neither names nor files
  match. Refused: a changed copy in `extern/`, which nothing checks; a fork of ours, a second repository to keep in
  step; patches put on at a fetch.
- **MyGUI is compiled from its own archive, at upstream's version** *(user)*, by a target of the tree's
  (`extern/mygui`): a new version is a URL and a hash, with no set to rebuild, and the sanitizers see inside it. A
  folder, since the fetched code's flags reach a subfolder's targets alone. Refused: its CMake project, which sets
  options for whole directories; its sources copied in, which pays only for a patch; its MSDF fonts, which nothing
  uses.
- **A third party's warnings are off, not fixed.**
- **CMake's own warnings are errors**, by the presets.
- **A loop the release link warns of is written by hand**: Clang cannot unroll libstdc++'s `std::find_if` over an
  iterator whose step may throw, and the ThinLTO link has no switch for that one warning
  (`.notes/research/2026-12-04-unroll-warning-at-the-release-link.md`). Refused: `--fatal-warnings`, since the ThinLTO
  cache replays no warning; `--no-warnings`. Nothing holds the next such loop but a cold link's output.
- **MSVC's unreachable code (C4702) is asked of the debug flavour alone**: under link-time code generation the linker
  finds it for the one program it links, so a library's function that another program runs fails the build.
- **A build is of a Git clone**, which names the dependency set and the version.
- **A sanitizer over the whole build**, warnings still errors; `address` adds UndefinedBehaviorSanitizer, which recovers
  from nothing, so a finding ends the run. The fetched libraries go without the latter, as without their warnings: what
  it finds there is theirs, and SDL's copy of nothing from a null pointer ended the game.
- **Uninitialised memory is filled, not tracked**: the asan flavour gives the stack and the heap a pattern
  (`-ftrivial-auto-var-init`, `max_malloc_fill_size`), so a read of it fails a test whose result it reaches. Refused:
  MemorySanitizer, which needs [all of a program's code](https://clang.llvm.org/docs/MemorySanitizer.html)
  instrumented, so libc++, a second dependency set, and a compiler cache CI has no room for.
- **The game runs under AddressSanitizer in CI**, through the integration tests on the asan leg, as in upstream's
  pipeline.
- **Leaks are checked where no device is opened**, since a driver holds heaps for the life of the process; what a
  library keeps is listed in `cmake/leaks.supp`, and a leak of the tree's own only while the issue log holds it.
- **Under ThreadSanitizer a program answers a `pthread_` function asked of the C library by handle**
  (`components/platform/tsanlookuplinux.cpp`): NVIDIA's driver asks for `pthread_create` through `dlvsym`, past the
  interceptor, and its first thread died ([LLVM issue 165104](https://github.com/llvm/llvm-project/issues/165104)).
  Refused: the GPU binary left out of the flavour, which checked no device-side thread; Mesa's software driver, whose
  subgroups are too narrow for the trace.
- **The standard library's assertions in every flavour but release**, those that change no layout. Refused:
  `_GLIBCXX_DEBUG` and `_ITERATOR_DEBUG_LEVEL`, which do; libc++, a set and a runtime of its own.
- **Hardened as
  [OpenSSF](https://best.openssf.org/Compiler-Hardening-Guides/Compiler-Options-Hardening-Guide-for-C-and-C++.html)
  lists, the set and the tree alike, in every flavour**, since the set's libraries parse most of the untrusted files the
  game reads. Checked calls are off under a sanitizer, which does not support them ([AddressSanitizer
  FAQ](https://github.com/google/sanitizers/wiki/AddressSanitizer#faq)).

## Shaders and tables

- **A shader's arithmetic is the build's**: every float operation Vulkan leaves open is pinned and nothing is fused
  (`components/rtxvulkan/spirv/spirvpin.hpp`), so every compile of a module computes the same frame
  (`.notes/research/2026-10-22-pinned-arithmetic-cost.md`). The structures both languages read are headers that compile
  as C++ and GLSL.
- **The game's shaders are compiled into it** as word arrays, as ANGLE's are. Refused: `#embed`, which MSVC lacks; an
  assembler's `.incbin`, a second route.
- **What a start would compute from no content is made by the build**, each table held to its maker by a test, and by
  one program, a verb a step (`openmw-rtx-build`).

## Presets and the driver

- **A preset for every step**; `omw` adds only what CMake has no step for: the fetching, the formatting, the listing
  check, the harness's verbs.
- **Everything the driver writes is under `out/`.** Refused: the system's temporary folder, which a reboot empties of
  the dependency set and of the symbols `omw crash` reads.
- **Four flavours, each building every program, the tests and the benchmarks**: `debug` (the gate's and CI's), `release`
  (measured, and the archive's), `asan`, `tsan`.
- **Every flag in one file**, `cmake/Flags.cmake`; what the set shares is under `vcpkg/`, which the triplets hash, so an
  edit rebuilds the ports it reaches. `omw` configures a folder afresh when either moves, as CMake reads `_INIT` flags
  once.
- **The game's code as objects** (`openmw-lib`): under MSVC's link-time code generation its archive neared the 4 GB an
  archive holds. For the same limit release takes `/Zi`, where the other flavours keep `/Z7` for ccache.
- **As many links at once as the memory holds** (`cmake/Links.cmake`).
- **Identical code is folded in release alone.** Refused: `-ffast-math` and `/fp:fast`, against the float rules;
  `-fvisibility=hidden`, `-fno-plt`, `-gsplit-dwarf`; profile-guided optimisation, which needs a GPU CI lacks.
- **No precompiled headers**: they save under a fifth of a clean build, slow a cached one, and compile a file that
  forgot an `#include` (`.notes/research/2026-11-11-precompiled-headers.md`).
- **Link-time optimisation in every release build**, so a number is quoted from the program that ships; ThinLTO on
  Linux, its cache sized for two builds. Refused: the archive alone, which measured a program nobody runs; full LTO, no
  faster for six times the link (`.notes/research/2026-11-12-full-lto-against-thinlto.md`).
- **The test binaries' own files at `-Og`** (`.notes/research/2026-11-11-test-binaries-at-og.md`).
- **The driver owns the translations' source list**, as KDE's `Messages.sh` does, and runs the set's `lupdate`. Refused:
  `qt_add_translations(SOURCE_TARGETS …)`, which needs a configured build and adds strings to upstream's files; a
  system's `lupdate`, which can write a file differently.
- **The driver's tools are fetched by digest and never installed**, so a desk and CI run the same files. Refused: `pipx
  run <tool>==<version>`, which fixes a version and no file; a requirements file, a second place for pins beside
  `pins.py`.
- **A remote run has ended when the file it writes last is there**, since `ssh` answers [255 for its own
  failures](https://man.openbsd.org/ssh) and a dropped link looks like an ended run.
- **One harness a host, by a lock on an open file**, which [goes with its last
  holder](https://man7.org/linux/man-pages/man1/flock.1.html), over the build and the run. Refused: `schtasks`' status,
  a word in the host's language; a lock around the run alone, under which another run changes the build.
- **A run on Windows is ended by its process tree**, as `schtasks /end` [stops only the program the task
  started](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/schtasks-end).
- **A comment's `Type::member` is looked up by a script over the text** (`omw lint doc-names`). Refused: Clang's
  [`-Wdocumentation`](https://clang.llvm.org/docs/DiagnosticsReference.html#wdocumentation), which checks no member.
- **A member a header initializes is made by a named function, and the gate refuses a lambda there**: MSVC numbers a
  class's lambdas by the source that includes the header, and the linker keeps one definition a number, so a member was
  made by another's.

## Archives

- **An archive builds what it installs and nothing else** (`openmw-installed`).
- **The game alone, with neither the editor nor the console tools** *(user)*, which are not in the tree: upstream's edit
  and unpack the same content, and the editor held a third of the merges that conflicted.
- **Named `OpenMW-RTX-<version>`.** Refused: a bare `OpenMW-`, which reads as upstream's.
- **One symbols file for both systems** *(user)*, so whoever reads a crash need not know the player's: the two stores
  share no path. Its zip wraps the store in a folder, as the release zips every folder alike, and `omw crash` finds the
  store wrapped or not. Cost: a reader fetches both systems' to use one.
- **An archive carries what a program reads, by name** (`cmake/Install.cmake`). Refused: the resources folder whole less
  what is known unused, which ships whatever upstream adds next.
- **One portable layout**, every file beside the programs. Refused: the system-install branch; CPack.

## Formatting

- **clang-format and gersemi, each at one exact version**, as a layout moves between versions
  ([cfe-dev](https://lists.llvm.org/pipermail/cfe-dev/2017-June/054351.html)).
- **The layout departs from upstream's for the reader** *(user)*: a namespace's contents are not indented and its end
  names it, a brace opens on its statement's line and stands round a single statement too, a wrapped signature takes a
  line a parameter, and definitions stand a blank line apart. `.clang-format` holds the rest.
- **C++ and GLSL are LF on every clone**, so Windows formats byte for byte as Linux.
- **Upstream is read in the fork's layout**, for a diff (`omw upstream-diff`) and for a merge (`omw upstream-merge`).
  Nine in ten lines the fork changed in upstream's files are layout, and git tells a moved file by its likeness to the
  one that went. So laid out, a diff shows what changed, and upstream's edit lands in the file the fork moved its own to
  and conflicts only where both changed a line. Refused: a merge driver of git's, which is handed one file at a time,
  after git has looked for the moved ones; a list of every move kept by hand, which goes stale.
- **What the fork renamed for all of upstream's code is a rule of the tree's spelling** (`driver/renames.py`): a header
  that hundreds of files include, and the names that went with it. `omw format` writes the fork's names and refuses the
  old ones, and the merge reads upstream through the same rule, so neither goes stale unseen. A name moves by itself
  and not with its namespace, unless all of that went one way. Refused: the old names kept as aliases, a second
  spelling for good.

## Dependencies

- **Every library from one vcpkg set, built static**, as upstream's Windows set is
  ([OpenMW/openmw-deps-build](https://github.com/OpenMW/openmw-deps-build)). Refused: the system's packages, a version
  per desk; FetchContent for Qt and FFmpeg; Conan.
- **clang-tidy at the compiler's release, built in the set**, so a finding is the compiler's own reading. Refused: the
  PyPI wheel and the registry's `llvm` port, both behind the compiler; kernel.org's LLVM, which carries none.
- **A set built once for its inputs and published** as `deps-<digest>`, pruned to what the tree links or runs
  (`.notes/research/2026-11-11-dependency-set-size.md`).
- **Line tables on Linux, full CodeView on Windows**, where MSVC has none smaller
  ([Chromium](https://chromium.googlesource.com/chromium/src/+/main/build/config/compiler/BUILD.gn)).
- **Static where the licences permit, which is everywhere the tree links**: the LGPL's libraries into a GPL program
  whose source its users receive ([FSF](https://www.gnu.org/licenses/gpl-faq.html#LGPLStaticVsDynamic)), every port's
  licence shipped beside it.
- **The system keeps what it opens for the programs**: glibc, the GL stack, X11, Wayland, fontconfig, ALSA, and
  libxkbcommon, which reads the host's keymaps. The Vulkan loader is the one library shipped.
- **A port's fix is an overlay of that port, never a triplet flag**, which every port's ABI hash reads.

## Systems and compilers

- **Linux and Windows alone**; `upstream.yml` keeps every other system's files deleted at a merge.
- **AlmaLinux 8 with gcc-toolset-15 for CI's Linux legs, the set and the release**, so the AppImage runs on glibc 2.28,
  as manylinux_2_28 does ([pypa/manylinux](https://github.com/pypa/manylinux)). The tsan leg runs on the runner itself,
  as Docker's seccomp refuses the `personality` ThreadSanitizer calls. Linux's symbols are dumped outside the image, as
  `dump_syms` needs a newer glibc.
- **One compiler and linker on Linux: the pinned Clang and its lld**, over GCC's libstdc++; MSVC on Windows.
  `cmake/Checks.cmake` refuses any other. No contraction, so arithmetic rounds as written. Refused: GCC, whose link-time
  optimisation broke the Qt programs against the static Qt ([GCC PR
  105933](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=105933)); mold, which reads no bitcode in that build; libc++,
  which brings no start files or compiler runtime.
- **CI's caches are saved on master alone and restored on every branch, each in one copy** (`omw caches`): a copy saved
  beside the one it replaced passed the repository's 10 GB, and eviction took a live one.
- **Master's CI checks the latest commit alone** *(user)*: a push cancels the run before it. The lint's
  store is written as the run goes and saved after a cancel too, so the next run goes on from it.
- **A merge of upstream starts master's CI itself**, as GitHub starts none on what a workflow's own token pushes
  (`.notes/research/2026-12-22-upstream-merges.md`). Refused: merging as the app that opens the pull request, by an
  exchange no document describes.
- **The job after an agent's lays its tree out, and the agent's own runs nothing of it**, GitHub's pattern for
  [untrusted code](https://securitylab.github.com/resources/github-actions-preventing-pwn-requests/): `laid-out` formats
  the merge and holds no secret. Refused: denying the agent the driver's files, or running master's copy of
  them, since a formatter's configuration carries code too.
