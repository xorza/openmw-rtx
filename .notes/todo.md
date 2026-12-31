# To do

refractive crystals
concat loading screens into one
navmesh for changed tiles, like built houses
promot stuff out of rtx branch
misc to common, see what else to common
match upstream files with moved in this fork for simpler diff
move the fork's own code from OSG's vectors to glm

## Once the dependency set `477dfca4992f0b87` is published

- `driver/pins.py` names it with its checksums, and `master`'s CI is green
- the "Upstream merge" workflow is enabled again; off, no daily merge comes
- a trial run of the release workflow: its Windows package builds, and one symbols file made of both systems' reads a
  crash of each with `omw crash`; Linux's was read so on 2026-12-31

## Check by hand

- the clock keys, in `./omw release exec ./openmw-rtxtool view`:
  - Page Down held back over a midnight, then Page Up on again: the date and the moons follow, and the picture never cuts
  - Insert and Delete step a day on and back, and keep the hour
  - `/` pauses the clock and runs it again, `,` halves its speed and `.` doubles it
- the main menu's version text at `font size = 18`: both lines whole

## Prompts

```text
/optimize-perf rtx renderer, make sure implementation is canonical and idiomatic, see if you find inconsistencies or issues - fix them,
try and reduce register and spill memory usage, analyze rtx shaders, denoiser, fsr. etc.  bench and profile vanilla, mfr and pbr,
make sure to test and bench on the handheld and on the Windows machine (their hosts named when asked), optimize kernels, registers and reduce spills there as well,
test. investigate any issues incountered for canonical and idiomatic fixes and apply them. at the end run tour for all the mw flavors on all 3 devices and analyze logs and performance
```
