# To do

refractive crystals
navmesh for changed tiles, like built houses
consolidate all io api
show window with progressbar before starting the load. 
make sure progressbar doesnt restart while loading - it should be continuous
preload navmeshes same way as distant lands?
consolidate threading api 
rtx nullrenderer - promote to non rtx, 

## Check by hand

- the clock keys, in `./omw release exec ./openmw-rtxtool view`:
  - Page Down held back over a midnight, then Page Up on again: the date and the moons follow, and the picture never cuts
  - Insert and Delete step a day on and back, and keep the hour
  - `/` pauses the clock and runs it again, `,` halves its speed and `.` doubles it
- the main menu's version text at `font size = 18`: both lines whole
- a crash of a release's Windows package, read with `omw crash` against that release's symbols file
