# AGENTS.md

## What this is

A fork of OpenMW whose purpose is a **ray-traced renderer**: a 2002 game made to look astonishing on current hardware —
ray-traced visibility, path-traced indirect light, vanilla textures lit as they were painted. Upstream OpenMW
stays the host engine — cells, references, physics, scripts, animation, weather, GUI — and stops owning the picture.
Vanilla content and the PBR replacers made for OpenMW are read as they are: what a replacer's companion maps add reaches
the trace, and a vanilla picture does not change because the renderer can read them.

Read `apps/openmw/mwrender/renderer.hpp` and its callers before changing the renderer seam, and follow scene or resource
data back to its owner before changing how the ray tracer consumes it. What the tree, `--help` or a commit already
answers does not belong here.

## Rules

- **Upstream code changes for a reason, and then properly** *(user)*. Two reasons are enough, without asking: the work
  at hand integrates more cleanly, canonically or idiomatically with the change, or the code is a clear bug or an
  obviously bad design. Without one it stays as it is, as every changed line can conflict at a merge; its style, names
  and comments alone are no reason.
  - A change is the structural solution, in the layer that owns the problem, never a shortcut or a hack that makes room
    for the fork's code. The diff stays small, but never at the cost of reuse or of the abstraction's quality.
  - Each is recorded in [`.notes/UPSTREAM.md`](.notes/UPSTREAM.md) with its reason, in the same change. An unrecorded
    one that you did not make is reported and left alone.
  - A clear bug or an obviously bad design met beside the work may be fixed there and then. The user's general rules
    would protect upstream code and log what they find in it; this rule wins over both.
- **Both renderers stand behind one interface** that exposes no implementation detail. Where the game would branch on
  which renderer it has, the seam abstracts the question instead. One binary ships both, and the game starts the ray
  tracer alone: a start it cannot make ends in the fatal error box, and the OpenGL renderer stays built and unstarted
  so that upstream's code merges as it stands.
- **A save is in upstream's format, the same and not merely compatible** *(user)*: the same records, fields, order and
  format version, so a save goes from either build to the other and back with nothing lost. What the fork has to keep
  that upstream's save has no place for stays out of the save.
- **Target hardware**: NVIDIA RTX 20 series and later, AMD RDNA 2 and later. A vendor the machine has no card of is
  stood up under Mesa's drm-shim, which compiles every kernel and executes none.
- **Tried, declined, and not to be proposed again**:
  - opacity micromaps (`VK_EXT_opacity_micromap`) for the cutouts: no faster, and longer loading;
  - async compute (the next trace on a second queue beside this frame's reconstruction): 0.1–0.2 ms gained;
  - hashed alpha (Wyman and McGuire 2017) for the soft edges, a cut fixed to the surface in place of one drawn each
    frame: a moving frame stayed noisier than under the upscaler's jitter, and the edges converged harder, with more
    fireflies;
  - Shader Execution Reordering (`VK_EXT_ray_tracing_invocation_reorder`): its sorting cost 17–23% of the trace, and it
    shuts out Mesa's drivers;
  - fixes to the rasterizer alone where the ray tracer already does right, such as its object paging's copy of a
    `NightDaySwitch`'s authored child.

## Where things live

**Vulkan behind an API-neutral core**, not a portability layer. A fact about Vulkan that leaks into the core is a bug
whether or not a second backend ever arrives. `docs/architecture.md` is the shape as a reader meets it: the seam, the
layers, who owns whom, the order a frame is computed in. It lists the documents that hold each system's decisions, and
the headers hold the detail.

- `components/common/` — what is general, a library a concern, over the standard library and glm alone.
- `components/rtx/` — the core: what the scene _is_, the light transport. No graphics API, no game headers.
- `components/rtxvulkan/` — the backend. What is true of an API lives here and nowhere else; the two places that stand
  one up name `VulkanRenderer` and nothing else does.
- `components/myguirtx/` — MyGUI's backend.
- `components/contentstore/` — what is derived from the content, kept on disk across sessions.
- `components/nav/` — the navigator, in place of upstream's, a library a folder; `docs/navigator.md`.
- `apps/openmw/mwrender/` — the seam `MWRender::Renderer`, `GlRenderer` beside upstream's files, and the game-side
  owner in `rtx/`.
- `apps/rtxtool/` — the harness: what a run visits and what a place came to in `model/`, in `instruments/` what a
  measured run is taken with, none of which knows a world, and in `hosted/` what drives the game, the program's alone.
- `components/testing/` — what any test may use; `apps/components_tests/rtx/support/` what builds a scene or a device.
- The fork's code stands in folders by responsibility, a library each, which names the libraries it includes from
  (`cmake/Libraries.cmake`). `SourceTreeTest` and `omw build` hold the names, so a dependency that would close a cycle
  is a file in the wrong folder or a file to split.
- `extern/` — what the fork takes as it is. A library the fork has to change becomes its own code in `components/`,
  beside its user (`docs/build.md`).
- `docs/` — the fork's design documents, a system each. A decision is one bullet in its system's document, and the code
  cites it by document and title.
- `.notes/` — working notes: `UPSTREAM.md`, `ISSUES.md` (open issues), `PERF.md`, `todo.md`, a proposal while its work is
  open, and in `.notes/research/` dated measurements, which the design documents cite.

## Verification

`./omw [flavour] <verb>` is the one way in; `./omw help` lists the verbs and the flavours, and
`./omw exec ./openmw-rtxtool --help` the harness's options. The flavour is `debug` unless named; `release` is the build
a number is quoted from.

Three kinds of content load the renderer differently; where each installs, and the profile that names it, is the
machine's:

- vanilla Morrowind, what the player's `openmw.cfg` names and every suite has been measured on;
- a large mod list with Tamriel Rebuilt, such as the Morrowind Fullrest Repack, taken through its own profile with
  `--replace=config --config=<profile>`;
- Morrowind with PBR replacers stacked by a profile of their own: the content a measurement of companion maps, texture
  memory or residency needs.

The user runs the harness through the Zed tasks in `.zed/tasks.json`, one task a profile.

**Building and testing**

- Compiling is not verifying. Whether a change compiles is one source's object: `./omw exec ninja "$PWD/<source>^"`
  from the root, since `build.ninja` names sources by absolute path, and a header through one or two of its includers.
  Then build the targets you touched and run the covering binary with a filter: `./omw test <binary>
  --gtest_filter=...`. `./omw tidy --changed` lints what the working tree changed; `./omw lint driver` before a push
  that touches `driver/`.
- `./omw test` once before saying it works mid-round. The GPU binary fails without a device rather than skipping, so a
  green run means a device ran it. A shader change is checked against the validation layers by `check`, not by a test.
- `./omw gate` once at the end. It runs every suite, the whole clang-tidy and `check` itself, so none of them runs
  again beside it; its `repeat` walks one pair, so the ten a change to what a frame reads owes still run on their own.
  Never a gate beside a build or another gate, and never two runs at once: they share the card.
- `./omw release test` before a release, on Linux and on Windows, each on a machine with a card. The gate and CI
  build the release flavour's programs and none of its tests, and CI has no device: a test that reads what the
  flavour changes has passed in the debug flavour and failed here.
- `./omw asan test` before a release, on Linux on a machine with a card: CI's asan leg has no device, so the backend's
  host code runs under a sanitizer nowhere else.

**Checking a rendering change** — through the harness at the places in `files/rtx/views.cfg` and the suites in
`files/rtx/benches.cfg`, never by opening the game window; `view` is for what only a window shows.

- `./omw shot --views=all --map --upscaler=off --out=<dir>` before a change and `--against=<dir>` after it names the
  pictures the change moved. Narrow an investigation to its place, and run `all` last. Keep the baseline outside
  `/tmp`, whose cleaner empties it. `--upscaler=off`, because an upscaled picture moves with anything its history saw.
- `./omw noise` holds the frame's noise against its own frames averaged, with each place's bias and fireflies. Its legs
  show different faults: `--strafe` and `--walk` a history length or a filter's reach, `--cut` the fireflies after a
  cut, `--upscale=native` a temporal filter that fetches its history off the pixel. An A/B is
  `./omw release noise --ab=<switch>`, with `--still` for a switch that touches short histories. Narrow it to one place
  and leg first; the suite is the verdict.
- `./omw release nav --ab` after a change to the navigator, its shapes or its paths holds the tree against `HEAD`, or
  `--ab=<revision>`: the pathgrids' edges, the walkers, the meshes that moved and the times of a tile's build, on each
  content an `--each=<label>:<args>` names. `--only=edges,meshes` while working, all of it last. By hand,
  `./omw release nav --out=<dir>` before and `--against=<dir>` after names the edges of the content's pathgrids that
  lost their way; `--walkers` sends creatures over the legs of `files/rtx/walks.cfg` instead. An edge may have no way
  for good reason, so only the comparison is a verdict. It shares the places out over as many processes as the free
  memory holds; `--parts=1` to time the questions.
- `./omw kernels > before.txt` before a shader change and `--against=before.txt` after it names the kernels it moved.
- `./omw repeat --pairs=10` after touching anything a frame reads: two processes walk one place with the upscaler and
  the denoiser off, and must agree frame for frame. A pair that finds nothing has found nothing. Read a difference with
  `--exposure=1` and `--pictures`. The denoised frame is not bit-exact on every card (`docs/light.md`), so a
  difference in the composed frame alone is the card's.
- `./omw release tour --every=1` before a release, once a content: it flies every land cell and the largest rooms and
  fails on a fault met anywhere. A tour flies every fourth land leg and every fourth room unless `--every` says
  otherwise, a fair sample of a leg's frame times. What builds up over a flight shows only in the whole tour
  (`.notes/research/2026-11-20-handheld-rooms-resting.md`). `--plan` says what it will fly and for how long. To verify a
  fix or A/B a change, fly only the legs its question needs: `--legs=` takes `rooms`, `land`, legs by number, `a-b` and
  `a-` (the rest after a crash, with `--every=1`), each leg held against the same leg of a whole tour by its name.

**Measuring**

- `./omw release bench`, on a hot card, back to back, after a throwaway warm-up leg; never a sleep between runs. The
  first run after a shader change compiles the pipelines. On a weak machine bench at `--size=960x540`, the same size on
  both sides of an A/B.
- On a quiet desktop: start the run in the background and end the turn. In the foreground it runs under the agent's
  own redraws, and every row moves. The report's `card` lines name another process's work.
- The navigator's build: `./omw micro nav --out=<file>` before a change and `--against=<file>` after it says each
  stage's time and whether its output is the same. Judge by the content's own tiles: `./omw release nav --tiles=<file>
  --every=400` writes them, and `OPENMW_NAV_BENCH_TILES=<file>` names them to the bench. `./omw release nav --build
  --out=<dir>` times the whole preparation (`--every=8` a sample of it, `--cpus=N` on fewer threads), and
  `./omw record <dir>/nav.jsonl --against=<dir>/nav.jsonl` holds two of them together, the digest of all the tiles
  too. A change that moves a tile raises `Nav::TileStore::sVersion`.
- The content's reading: `OPENMW_CONTENT_BENCH_FILES=<file> ./omw micro content`, the file a path a line in the order
  they load. `read` is what a start does with them, `cells` every cell loaded as play does. Without the variable it
  reads a small file of its own, which only says that the bench runs.
- A new bench is one `openmw_add_benchmark` call in `apps/benchmarks/`.
- An A/B reads medians and the p99, never a mean — the zones' from the record `--json` writes, since the `gpu` row is
  each zone's share of the mean.
- Profiling: `./omw profile` for the CPU, into `out/release/perf/` (`--offcpu` says where it waits); read the full
  reports beside the summary. `./omw heap` for the heap, a tour's first leg under heaptrack into
  `out/release/heap/`, never heaptrack by hand: its interpreter can outgrow the machine's memory, and the verb holds
  the run to a cap. `--trace=<folder>` on a bench or a tour says what each thread waited for, read and worked on before
  the longest frames (`docs/vitals.md`), and `./omw reads` what a start read twice. For the GPU,
  `./omw release exec nsys profile ./openmw-rtxtool bench ...`.

## Conventions

**C++20, `.clang-format` at 120 columns.** The user's C++ rules (`~/.agents/rules/cpp.md`) hold for the code the fork
writes, with the additions below, which win where the two differ; upstream's code is brought in line only where
`.clang-tidy` checks one.

- **Includes in five blocks** a blank line apart: the file's own header, the C++ standard library, `<gtest/...>`,
  other libraries, `<components/...>` and `<apps/...>`, then quoted local headers — of the file's own folder only, any
  other folder spelled from the root. A block out of order carries a comment saying why.
- **Fixed-width integers, `std::`-qualified, and never a change of signedness**: `std::int32_t`, `std::uint8_t` and
  their kin, `std::size_t` and `std::ptrdiff_t` for sizes, counts, indices and differences; `char` for text, `int main`,
  and a library's own typedef where the value is its. `long` is chosen by its width, each by hand. `omw format` writes
  it, and a keyword kept on purpose carries `NOLINT(google-runtime-int)` with its reason.
- **The headers GLSL reads as well** are the one exception to `#pragma once` and the place the preprocessor still
  switches, and `shaders/portable.h` says why.
- **A part is named by what it knows, never by who uses it**: `rtx` for what names a ray, the traced scene or the
  renderer's frame, `components/common` for what names nothing of the project's (`docs/architecture.md`).
- **Vectors and matrices are glm's**, and what the scene graph or upstream's code hands over in OSG's is converted where
  it is met, through `components/convert`. A length is `glm::length(v)`; a product of matrices stands in the order
  opposite to OSG's.
- **A general system fact lives in `components/platform`.** A test of an `assert` calls `TestingOpenMW::expectAssertDies`.
- **A part tells how it is doing on the vitals board** (`docs/vitals.md`), which it takes by its constructor as it takes
  the threads and the files: a figure it stores where the number changes, a flag it raises where something is wrong,
  both declared beside its code. Small parts inside one return what happened, and their owner tells it.
- **GPU vendors stand behind one entity, as systems do**: one interface with an implementation file per vendor, chosen
  once, from the driver's identity at device creation or by CMake where a vendor's SDK is built in. Every other file
  asks a capability or an interface, never a vendor ID, a driver ID or a vendor's name; a branch on the vendor
  anywhere else carries its reason beside it.
- **Frame times are uniform**, and an average that hides a spike is not an answer. Work is _incremental_, never
  _batched behind a threshold_: a table recycles its slots, a resource is appended rather than rebuilt. What cannot be
  made cheap belongs off the frame path entirely, not on a rota. Report the p99 and the worst frame beside the median.
- **Loading is a hot path too**, its allocations held by a test as the frame's are. A loader is a persistent object
  owning its buffers: cells arrive while the game is running, so a spike taken at load is a spike a player feels.
- **Nothing is computed twice, and everything as early as it can be** — at initialization or at load. A frame reads
  what it was handed.
- **A shader's float arithmetic is the build's, not the driver's.** Every module is pinned
  (`components/rtxvulkan/spirv/spirvpin.hpp`), so GLSL is written as usual and an operation the pinning refuses stops
  the build. Nothing is fused, so every product and sum rounds where it is written, and an `fma` is refused.
- **One path through a shader.** A single computation covering every case beats a tree that skips work per lane: a
  factor of zero, a table lookup, a value selected without a jump. Divergence needs a measurement saying the branch
  pays for itself, named where the branch lands.
- **Asserts** guard contracts the code must keep, not data the world might supply. The tree ships every caller of its
  interfaces, so each contract is internal and a debug-only `assert`, hot paths included: the debug build every test
  runs in finds a misuse, and the release build pays nothing for it.
