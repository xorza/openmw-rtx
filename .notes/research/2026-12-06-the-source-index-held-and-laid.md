# The source index, held and laid — 2026-12-06

What the source index (`Rtx::SourceIndex`, a `StampedRecords`) holds in main memory for a session and what laying
it costs the thread that lays it, asked by two items of the renderer's review marked to confirm first: whether its
map of vectors is worth a flat layout, and whether its periodic write can land on the frame's thread. At
`c99ff05f70`, on the desk, a high-end NVIDIA laptop GPU and 64 GB; counters and timers added for the runs and
removed after them.

## What it holds

The Fullrest Repack's index, read at the start of a tour (`./omw tour --plan` under the Repack's profile):

| | |
|---|---:|
| keys, a source texture each | 22,844 |
| records | 31,165 |
| a record (`StampedRecords<SourceRecord>::Record`) | 136 bytes |
| records, at their vectors' capacity | 4.24 MB |
| names, of which on the heap | 0.79 MB, 0.81 MB |
| the file | 5.09 MB |

By the types, beside those: a map node a key (a link, a hash, a string and a vector, 72 bytes and its allocation's
header) and the bucket array, about 2.2 MB, in three allocations a key, 68,532 in all. The whole is about 7.8 MB,
340 bytes a key as the review reckoned. A flat layout (one buffer of names, one of keys, one of records) holds the
same records and names, 5.3 MB with its keys: **2.5 MB given back, of a process that holds 4.4 GB on the same
tour**.

## What laying it costs, and on which thread

`SourceIndex::serialise` over that index, three times at the start of a release run: **3.4, 3.1 and 3.1 ms**, the
encoding and the digest of 5.09 MB under the index's lock.

A cold content store, so that every header read files a record (`./omw tour --legs=1-3
--content-cache=<an empty folder>`, vanilla, a debug build): the game's own thread filed records, so it is among
the threads a write's claim can fall to. No write fell due in that run, the first waiting thirty seconds from the
start (`RecordWrites::sEvery`).

## What follows

- A write is laid at the most once in thirty seconds, in a session that read a file no session before it had, by
  whichever thread files the first record after the interval: the frame's among them, for 3 ms on the desk under
  the Repack. A session whose files stood as they were files nothing, and lays its index once, as it ends.
- Laying on the store's own thread would take the encoding off the caller and leave the lock: a `find` or a `file`
  from the frame's thread waits out the same 3 ms where it meets one. Only a copy taken under the lock in a
  fraction of that removes both, which is the flat layout's, at 5 MB a copy.
