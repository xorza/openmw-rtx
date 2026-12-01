# A place's load, by its reads

2026-12-01. A model is parsed through a stream whose buffer is 8 KiB (`Files::ConstrainedFileStreamBuf`), a `pread`
a refill, and a larger buffer was refused once ("A stream reads a request past its buffer straight into the caller's
memory", `docs/architecture.md`). Asked again here: do the reads show in a load?

**Measured**: the release harness's `shot` of `seyda-neen-ship`, vanilla Morrowind, the page cache warm, under
`strace -f -T -e trace=pread64,read`, at `8f32903db3`, which no longer reads a model whole for a hash before it
parses it. One run on the desk. The times are each call's as the tracer saw it, which adds its own stop to every
call, so they are a bound from above.

**The models' reads do not show.** The load read 1,137 models, 32.8 MiB of them, 29 KiB a model, and 914 images.
The archives took 5,688 `pread`s for 41.7 MiB, 4,094 of them a buffer's 8 KiB: 3.6 refills a model, where the 25
of a model of 200 KiB were the figure feared. Every read of an archive together spent 23 ms in the call, under the
tracer, in a load of eight seconds under it. No code follows from this: a buffer four times as large would take
three thousand of seven thousand calls and less than the 23 ms.

**The start reads more than the place does.** The content files' own reader took 17,756 `read`s for 137.6 MiB,
8 KiB each, 70 ms in the call, before any cell: upstream's reader, at the start alone.

**Not measured**: a cold page cache, where a read's time is the disk's and not the call's; a large content list,
whose models are larger; the handheld.
