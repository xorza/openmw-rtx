# Open issues

- **The game keeps every cell it loaded until it quits** (`MWWorld::WorldModel`'s `CellStore`s), and no cache's budget
  reaches them. Over the mod list's whole tour, 7,414 of them, the memory outside the caches grows from 1.5 to 4.4 GiB,
  about 430 KB a cell; vanilla's 2,205 add 0.5 GiB. Under a cap of 4 GiB the system ends the mod list's tour at its
  31st stop of 153 (`docs/research/2027-01-02-tours-under-memory-limits.md`).
