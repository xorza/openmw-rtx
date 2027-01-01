# What noting a wait costs

Before the locks, the threads and the files note what they do, what the noting itself would take. A small program of
its own on a high-end laptop CPU, the best of 400 rounds each, with a second thread alive so that glibc's locks are
real ones. Nothing here ran inside the game.

| | ns |
|---|---|
| a `std::mutex` locked and unlocked, nobody waiting | 15.3 |
| the same, tried first and locked only where it was taken | 17.2 |
| and the thread that took it written into it | 18.7 |
| a number only its own thread adds to (relaxed load and store) | 0.3 |
| the same with `fetch_add` | 5.7 |
| `steady_clock::now` | 16 |
| the thread's CPU time (`CLOCK_THREAD_CPUTIME_ID`) | 210 |
| the thread's `schedstat`, its file kept open | 330 |
| the same file opened, read and closed | 2,700 |
| a thread's page faults (`getrusage`, `RUSAGE_THREAD`) | 93 |
| one figure stored for others to read (relaxed store) | 0.2 |
| 256 figures copied into a row of history | 64 |

A read of 64 KiB, asked first with `RWF_NOWAIT`, which answers only from memory, and again without it where that gave
nothing:

| | ext4 | btrfs |
|---|---|---|
| in memory, `pread` | 3.8 µs | 2.1 µs |
| in memory, asked with `RWF_NOWAIT` | 3.7 µs | 2.0 µs |
| on an NVMe drive, `pread`, median of 30 | 148 µs | 140 µs |
| on an NVMe drive, asked first and then read, median of 30 | 147 µs | 141 µs |

- **Asking first costs nothing that shows**, in memory or not.
- **btrfs gives a file no block device to ask**: its `st_dev` is a number of its own, with no entry under
  `/sys/dev/block`, so whether the drive seeks cannot be read from the file.
- Not measured: how often a frame takes a lock, Windows, a hard disk.
