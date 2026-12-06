# Open issues

- `RtxPlatformProcessTest.whatTheProcessTookGrowsByWhatItDoesBetweenTwoReadings`
  (`apps/components_tests/platform/process.cpp`) fails on Windows where other tests run beside it: it spins sixty
  milliseconds by `std::clock`, which MSVC counts by the wall, and then holds the process's user and system time
  to forty; a gate on the Windows machine read 31.25 ms.
- `RtxVisibilityKernelsTest.noKernelSpillsPastItsCeiling` fails under AMD's Windows driver: `panes maps` holds 234
  registers against its ceiling of 192, the figure it held before its hit's colours were interpolated ahead of
  the rows (`docs/research/2026-12-03-resolve-order-registers.md`). The gate passed there at `rtx-v26.12.3`, and
  the one change to a shader between that and the kernel read at 234 is the scene's space begun at the corner of
  the cell grid nearest the eye (`bef32623b4`), which adds an instance's anchor to every transform a hit reads.
  The sphere map's floored divisor moves nothing there: the kernel reads 234 with it, without it, and with the
  floor inside the root.
- An emitter described again under another key (`EmitterResolver::add`, `held.mKey = key`) lets go of the key it held
  where it stands, on the frame's thread and outside `Released`, and the pair that key was made for stays in
  `ChainKeys` until a sweep that frees a material or an emitter.
- `RtxPresenterTest.aFrameUnderFifoWaitsForThePresentTwoBeforeIt`
  (`apps/components_tests/rtxvulkan/present/presenter.cpp`) holds four frames to 300 ms by the wall clock, and the
  whole test takes 299 to 305 ms run alone: a gate that changed nothing the presenter reads failed it once, its
  frames at 315.7 ms.
- `ConstrainedFileStreamBuf::seekoff` (`components/files/constrainedfilestreambuf.cpp`) empties the buffer on a seek
  of nought from the current position, so every `tellg()` has the next read fetch from the file again.
- Upstream's: `ImageManager::getImage` (`components/resource/imagemanager.cpp`) keys its cache by the path alone, so
  an image asked for with `disableFlip` and without it comes back as whichever caller loaded it first.
- Upstream's: `InputWrapper` (`components/sdlutil/sdlinputwrapper.cpp`) calls `mConListener` unchecked for the three
  gamepad touchpad events, where every other gamepad event checks it for null.
- Upstream's: `open` and `size` in `components/platform/filewin32.cpp` throw `std::runtime_error`, where the same
  two in `fileposix.cpp` throw `std::system_error`.
- Upstream's: an idle navigator worker wakes every 10 ms, the timeout `AsyncNavMeshUpdater::getNextJob`
  (`components/detournavigator/asyncnavmeshupdater.cpp`) waits for a job with.
- Upstream's: `PostProcessor::updateLiveReload` (`apps/openmw/mwrender/postprocessor.cpp`) sleeps 5 ms before it
  compiles each technique whose file changed.
