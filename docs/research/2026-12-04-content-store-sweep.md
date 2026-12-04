# The content store's sweep — 2026-12-04

What the start of a build the store's marker did not hold cost before the version stood in an entry's path, for
`architecture.md`, "An entry's file stands in its version's folder under its kind's". The report is GitHub issue 95.

- **A player's store**, 200,000 entries and 31 GB, by the report: the sweep read every entry's trailer in 463 s, 274 s
  of it one kind's 124,000 files, 2.2 ms a file. It ran first in the store's queue, so `prepared.manifest` and
  `sources.index`, handed every 30 s, were never written while it ran; a start that ended before it began it again,
  and each such start prepared every model again, 66,517 of 66,517 in 92 s against none of them in 12.8 s once the
  marker was written.
- **Nothing in that store was stale.** The sweep ran because `6f032f4194`, first released in 26.12.0, changed the
  marker from an eight-byte signature of the versions to their tables, and the old one read as no table; every
  pass's version and every kind is the same at `rtx-v26.11.10` and `rtx-v26.12.0`.
- **The desk's store**, 152,723 entries and 16 GB at format 3 on its NVMe drive, the page cache as a day's runs left
  it: every entry opened and its last 64 bytes read, as the sweep read them, in 5.07 s; the eight kinds' folders
  listed, 1,814 names, in 0.18 ms. A file took 33 µs here against the player's 2.2 ms, so a figure of the desk's
  says little of what a player waits.
