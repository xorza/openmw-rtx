# One wrong compile the caches kept — 2026-12-25

`RtxVisibilityTest.aShellIsDimmedByTheAirTheVolumeSaysIsInFrontOfIt` read a shell as black on every run, and the tree's
change to the lamps looked at fault. NVIDIA's driver (620.85.02, a high-end laptop GPU) had compiled
`spritecomposite.rgen` wrongly once, and the caches handed that compile back.

## Telling it from a fault of the code

Run the failing test with both caches empty: the build's `rtx-test-pipeline-cache` moved aside, and
`__GL_SHADER_DISK_CACHE_PATH` naming an empty folder. **One emptied alone proves nothing**: either still hands the wrong
compile back. A test that then passes was failed by a cached compile. The summary's "compiled" and "found in the
pipeline cache" do not say which: a pipeline out of the driver's own cache counts as compiled, and only its time tells.

## What was found

- **One entry of 123.** The driver's cache data is a list of zstd frames under fixed keys. Two caches of the same
  modules, each made from nothing, agree in every entry but for a few bytes that look like a time stamp. The bad one
  differs in the sprite composite alone: 533381 bytes for 532720, and an `llvm.nvvm.add.ftz.f32` that no good compile
  has.
- **That entry is the fault.** The kept cache file alone, beside an empty driver cache, fails the test. With the sprite
  composite renumbered, so that it alone compiles again, the test passes; with `visibility` or `direct` renumbered in
  its place it fails.
- **It came of a gate, and one shard of it.** The driver keeps a file for each process running at once. Of the five that
  held the kernel, the first had the wrong compile and the others the right one under the same key. A test run alone
  opens the first, so every run after the gate failed.
- **It did not come again** from cold caches: twenty runs of the one test, four processes at once on one driver cache,
  and two of the whole suite in its four shards left thirty copies of the kernel, every one right. Why the driver did it
  is not known.

## What was left as it is

- **The tests keep their pipeline cache**: without it the driver's own would hold a wrong compile as long.
- **The renderer does not check for one**: the file was whole and its digest right, so only a second compile of every
  pipeline would tell.

## A second one — 2026-12-29

`RtxVisibilityTest.aLampBehindTheWallTheEyeMeetsAddsNothingToTheAirASeenLampLights` failed in two gates and one
`omw test`, and passed alone, in other runs of the same step and in 34 compiles from empty caches. The same driver had
compiled `fogdepth.comp` wrongly once, again in a gate, and the air's columns ran past the wall.

- **One slot fails.** Six processes at once, each on its own file of the live driver cache and with no pipeline cache:
  the one that opened the slot `89` failed in three rounds of three, and the other five slots passed in every round.
- **One entry differs.** Of 472 keys found in two slots or more, one has other content than a time stamp's three bytes:
  175992 bytes in that slot, 176248 in the seven others that hold it. The variables it names are `fogdepth.comp`'s.
- **A test run alone proves nothing here**: it opens the first slot, and the wrong compile was in the second. Nor does
  a copy of a cache file: the driver compiles afresh beside it. The slots of the live cache are read by running as many
  processes at once, each opening one (`strace -f -e trace=openat`).

**Since then the GPU tests keep a driver cache of their own**, `rtx-test-driver-cache` beside `rtx-test-pipeline-cache`
in the build. A wrong compile still stays there: removing the two folders is what tells one from a fault of the code.
