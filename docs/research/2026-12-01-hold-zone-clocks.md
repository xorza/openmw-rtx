# The hold's zone against its loop, measured

2026-12-01. `check`'s `queue-held` held the timer's zone around the hold to the 8 ms asked, and failed once on a
low-end AMD integrated GPU under AMD's Windows driver: the zone's shortest reading over the 597 frames of
`island-crossing` was 7.99996 ms, the loop's own clock at 8 ms on every frame.

**The zone's shortest reading over 597 frames**, five runs of one build on that driver: 40 ns under the 8 ms once, and
120, 160, 160 and 200 ns over. A single frame's read 0.4 to 1.6 µs over. On the handheld under RADV, 320 ns over; on
a high-end NVIDIA laptop GPU, whose loop reads 8.000512 ms on every frame, the loop's own reading at the least.

**No step can be read off the readings.** The device states a tick of 10 ns on both AMD drivers and 1 ns on
NVIDIA's. The greatest count every reading is a whole number of came, over every zone of a run, to 10 ns on AMD's
Windows driver and under RADV and to 32 ns on NVIDIA's, and over the hold's zone alone to the same 10 ns on AMD's
Windows driver and 32 ns on NVIDIA's. Thirteen readings of the hold's shortest zone on AMD's Windows driver were
each a whole number of 40 ns, since the loop read a round 8 ms on those frames: over 960 frames of the stress pass
run alone (holds of 4 and 24 ms, sixty repeats of its test, the loop begun where its clock was seen to step, a
form tried on the way to the one below), the zone's
excess over its loop's own reading was a whole number of 40 ns on 951 and not on 9, at the least 400 ns and at the
median 16.4 µs.

**What Vulkan orders.** A timestamp write "defines an execution dependency on commands that were submitted before
it": "the first synchronization scope includes all commands that occur earlier in submission order", "the second
synchronization scope includes only the timestamp write operation", and "implementations may write the timestamp at
any stage that is logically later than `stage`"
([Timestamp Queries](https://docs.vulkan.org/spec/latest/chapters/queries.html#queries-timestamps)). Nothing orders
the write ahead of the commands after it, so a zone's opening timestamp may be written after the dispatch it stands
ahead of has begun, and the zone read shorter than the dispatch ran.

**The loop's own count.** The loop read its clock at its launch and left at the first reading the time asked past
it. A reading stands up to a step of the clock under its time, so the loop ran for as much as a step less than it
read: 1024 ns on NVIDIA's clock, whose loop read 8.000512 ms for a hold of 8, and 10 ns on RDNA's. Held until its
count stands over the time asked by the least two of its readings in turn differed by, which is the clock's step
or more, and stating the count less that, NVIDIA's loop counts 8.001536 ms and states 8.000512, and its zone reads
8.001536 at the least.

No zone of those 960 frames read under its loop: the one reading under was a frame of a whole run.
