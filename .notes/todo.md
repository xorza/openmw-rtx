# To do

refractive crystals

## Code

- `components/rtxvulkan/device/` in four ordered folders, `bringup → memory → queue → diagnostics`, held by
  `RtxSourceTreeTest`, when the backend is next opened for other work (decided 2026-12-06). `device/` and
  `device/memory/` include each other until then. `Graveyard` takes the two allocation handle types by forward
  declaration.
  - `bringup/`: instance, loaderlayers, validation, physicaldevice, requirements, extensionfilter, driverprofile,
    result, handles, owned, device
  - `memory/`: as today, less batch, uploads, stagingring
  - `queue/`: timeline, graveyard, readstamp, commands, batch, uploads, stagingring
  - `diagnostics/`: gputimer, zonecounters, faultreport, buffermarkers, markerring, notfinitecensus, pipelinecode,
    pipelinetally, pipelinereport, pipelinecache

## Prompts

```text
/optimize-perf rtx renderer, make sure implementation is canonical and idiomatic, see if you find inconsistencies or issues - fix them,
try and reduce register and spill memory usage, analyze rtx shaders, denoiser, fsr. etc.  bench and profile vanilla, mfr and pbr,
make sure to test and bench on the handheld and on the Windows machine (their hosts named when asked), optimize kernels, registers and reduce spills there as well,
test. investigate any issues incountered for canonical and idiomatic fixes and apply them. at the end run tour for all the mw flavors on all 3 devices and analyze logs and performance
```
