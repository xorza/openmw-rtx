# The threads and files of a start

Who starts threads and who reaches the disk, in the sources and in two traced starts, at `651667ab77`.

## In the sources

Counted by pattern over `apps/openmw`, `apps/rtxtool`, `components` and the video player in `extern/`. Left out: the
tests, the benches, `components/platform`, `components/threads`, the crash catcher, and the programs beside the game.

| | the fork's files | upstream's files |
|---|---|---|
| that reach the disk | 32, at 90 places | 37, at 117 places |
| that start or hold a thread | 20, at 28 places | 11, at 13 places |

- **The fork's threads all start through `Platform::startThread`**, named. Of upstream's files, `ResourceSystem` alone
  does. The work queue, the Lua worker, the physics, the sound's three, the menu's video and the video player's two are
  bare `std::thread`s with no name.
- **Nobody counts threads.** Each owner works out a number of its own from the CPU count: all (the kernels that draw),
  all but one (the content's preparation, the navigation mesh's), half (the texel hands, the rest of the kernels).
- **Almost every read of content already passes two functions**: `Files::openSharedFile` for an archive's entry and a
  loose file, `Files::openBinaryInputFileStream` for a content file.
- **The fork writes a file whole** (`Platform::writeWhole`), as do upstream's settings and saves. The Lua storage, the
  shader settings, the screenshots and the console's history are plain `std::ofstream`s.

## Two starts, traced

Release build on a high-end laptop, held to 16 logical CPUs, vanilla Morrowind: `bench` at `seyda-neen-ship` for 60
frames, under `strace -f` of thread starts, names, `openat` and `pread64`. Cold is an empty content store; the driver's
own cache was not emptied. One run each, and the card was shared with another process, so the times say an order and no
more. Files of the system are left out.

| | cold | warm |
|---|---|---|
| length of the run | 42 s | 6.5 s |
| files opened to read | 4,788 | 4,897 |
| opens of them | 17,713 | 5,560 |
| opens of a file opened before | 12,925 | 663 |
| of those, of content files (`.esm`) | 12,602 | 368 |

- **`Morrowind.esm` was opened 11,406 times in the cold start**, and `Bloodmoon.esm` 1,197 times. 12,229 of the opens
  were the hands that build the navigation mesh, 322 the cell reader. `ESM::Land::loadData` opens the content file by
  name for each cell's land and closes it after. What the opens cost was not measured.
- **At most 54 threads were alive**, 4.5 s into the cold start, with those of the libraries and of the crash monitor
  among them. 16 had no name.
- **Two batches that each size themselves for the whole machine ran at once**: the 15 hands of the preparation lived
  from 4.5 to 7.3 s, and the 7 of the kernels' compile from 3.0 to 7.6 s. That is 22 hands for 16 CPUs. What it costs
  is measured below.

## What the overlap costs

`bench` at `seyda-neen-ship` with the content store and the driver's kernel cache both empty, three runs each way, one
of each kind after the other, on a quiet machine, with no tracer. A library loaded before the harness noted when each
thread began and ended, and set the priority of the hands that compile the kernels a played start does not wait for.
Medians, in seconds; "done" and "begun" count from the start of the compile.

| those hands at | the kernels a start waits for, done | preparation begun | done | it took | later kernels done |
|---|---|---|---|---|---|
| normal priority, as now | 1.01 | 1.88 | 3.11 | 1.22 | 3.47 |
| nice 10 | 0.99 | 1.84 | 3.11 | 1.22 | 3.52 |
| idle | 1.00 | 2.01 | 3.09 | 1.08 | 3.66 |

- **The overlap costs the preparation about 0.14 s**, and idle priority wins that back. Nice 10 changes nothing.
- **Idle priority ends the later kernels about 0.2 s later.** They take 12 to 13 s of CPU in all.
- **When the preparation begins varies by up to 0.5 s from run to run**, so its end shows no difference in three runs.
- Not measured: a large mod list.

## Idle priority, as built

The harness with those hands at either priority, switched by a variable, and told to wait for no more kernels than a
played start does. Each run began with an empty kernel cache, the two kinds in turn, on the same machine.

**With the content store empty too** (eight runs of each, 16 logical CPUs, medians): the preparation took 1.37 s beside
hands at normal priority and 1.21 s beside idle ones, and the later kernels were done after 3.0 s and 5.4 s. They were
done before the first frame either way, as the navigation mesh of the world is built first.

**With the content prepared before**, as after a driver update, frames are drawn while those kernels compile. Three runs
of each, held to fewer CPUs, 1,500 frames at `seyda-neen-ship`, medians, in ms:

| CPUs | those hands at | frames beside the compile | median | p95 | worst | compile done |
|---|---|---|---|---|---|---|
| 8 | normal priority | 354 | 4.96 | 5.84 | 35.6 | 3.1 s |
| 8 | idle | 382 | 4.92 | 5.84 | 36.3 | 3.1 s |
| 4 | normal priority | 1,105 | 5.19 | 7.40 | 41.9 | 6.8 s |
| 4 | idle | 1,499 | 4.79 | 5.89 | 33.6 | 8.1 s |

- **No frame waited for an idle hand**: past the first 30 frames, in which the world appears, the worst was 17.5 ms and
  15.8 ms with idle hands, and 18.8 ms and 16.6 ms without.
- **A run that waits for every kernel waits longer where the cache is empty**, as the harness does: by the 2.4 s above,
  and for as long as other programs keep every CPU busy.
- **The idle priority stays with the hands**: the driver started no other thread at it.
- Not measured: a machine whose every CPU another program keeps busy, where those kernels may never be done and every
  frame draws with the full tuple, and Windows.
