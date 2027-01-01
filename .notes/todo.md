# To do

refractive crystals
navmesh for changed tiles, like built houses

audit reach of threading and fsio and see where them could be removed
audit thread priorities
audit exceptions





## Once every thread and file goes through one place

Each needs `proposal-threads-and-files.md` done first. Measure before improving.

What to measure about threads:

- a batch's pieces of work: asked, started, done, so how long each waited and ran; the median, the p99 and the worst
- each thread's time on a CPU against its life, which tells an idle one (`Platform::cpuTimeOfThisThread`)
- how many hands are at work at once against the CPUs there are, and for how long there are too many
- what the frame's thread waited for, how long, and which thread it waited on
- locks, by their names: how often one was taken already, and for how long; the thread that waited notes it, in a record
  the thread system keeps for it, so no list of all locks is needed
- threads the libraries start, counted from outside (`/proc/self/task`, a snapshot on Windows)

What to measure about files:

- for each file: opens, reads, bytes, time, and which threads
- files opened again, and bytes read again
- anything opened or read on the frame's thread while the game is played
- sizes of reads, and how many go on where the last one ended
- writes, syncs and failures
- reads the system had in memory against those that went to the disk (`preadv2` with `RWF_NOWAIT`, Linux alone)

Where it shows:

- rows in the harness's record, so an A/B compares them, and a table at the end of a run
- a trace of threads and files over time in a format Perfetto opens, so there is no viewer to write

What to improve or enforce with it:

- one pool for all computing, by priority, if the batches are seen to slow each other
- work behind a running game at low priority
- an assert that the frame's thread opens no file during play, and that a file is not opened over and over
- one reader at a time on a hard disk, and many on an SSD; the system's word on which it is can be wrong
- the preparation reads an archive in the order it lies on the disk
- a test makes the disk fail: a read cut short, a full disk, a file that is gone

## Check by hand

- a crash of a release's Windows package, read with `omw crash` against that release's symbols file
