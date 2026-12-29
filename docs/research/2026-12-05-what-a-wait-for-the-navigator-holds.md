# What a wait for the navigator holds — 2026-12-05

What the frame's wait for the navigator's tiles (`AsyncNavMeshUpdater::waitUntilJobsDoneForNotPresentTiles`) is made of
once a changed tile is kept (`2026-12-05-a-crossing-waits-behind-tiles-built-again.md`), and what each fix took off it.
Vanilla's whole tour (`./omw release tour --every=1`) on the desk at `712b9f91c9`, under a trace that was not committed.
The candidates were switches of one build, a flight each. A flight's length moves by a second between two alike, so a
wait is read from the trace.

## As it was

Over six flights with the store full:

- **72 to 75 waits a tour, 1.34 to 1.48 s together**: 57 to 62 on arriving by teleport, none over 39 ms, and 12 to 15 at
  a crossing in flight, 284 to 385 ms, the longest 40 to 101 ms.
- **Half of a wait passed after its last tile came in**: nothing woke it, so it slept to its own 20 ms tick.
- **Over a quarter was work nothing waited for**: the worker took the nearest job by the straight line, where the wait
  stands on the tiles the mesh lacks within five by the sum of the two axes.
- **The rest was the tiles' own work**, 412 to 454 ms, with about 380 builds a flight of tiles the store missed. All but
  13 to 24 of the 1,883 to 1,889 misses came to no mesh, which was never written, so each flight built them again.
- **A job whose tile was locked was put off by the 250 ms update interval** with the worker idle, 510 to 544 a flight.
  Two waits in ten flights stood on one, for 79 and 101 ms.

Over an empty store a flight waited 131.6 s, 127.0 of them at crossings and 30.2 on builds nothing waited for.

## What each change takes off

| over the full store | waits at a crossing a tour, ms | the longest, ms | every wait, ms |
|---|---|---|---|
| as it was | 284 to 385 | 40.4 to 101.4 | 1343 to 1483 |
| the wait woken when a job ends | 266 | 78.9 | 743 |
| the mesh's absent tiles first, by the straight line | 286 | 40.5 | 1333 |
| woken, the wait's own tiles first, a held job run at unlock | 200 | 33.0 | 558 |
| those, and a tile with no mesh kept | 97 | 15.6 | 408 |
| those, and the waiting frame runs its jobs too | 71, 80 | 14.3, 19.0 | 285, 274 |
| those, and two workers in its place | 89 | 15.6 | 319 |

- **The order gains nothing while the wait sleeps through it**, and waking alone leaves the other work between.
- **The wait's own test is the order that leaves nothing between**: over an empty store 0.3 s of work nothing waited
  for, against 24.8 s by the straight line.
- **A second thread halves what is left**, the frame's or another worker's alike over a full store. Over an empty one
  two workers waited 43.4 s at crossings and the helping frame 58.0. Neither was built.
- **The store's reader nearest first or in the order asked**: no difference.
- **A build that comes to no mesh ends at one place**, contours built and none found. Recast returns false on some
  failed allocations and logs nothing, so its log does not tell a failure from an empty tile.

## As built

| | waits at a crossing a tour, ms | the longest, ms | every wait, ms |
|---|---|---|---|
| the first flight over the store the release before left | 160 | 33.7 | 590 |
| three flights after it | 80 to 92 | 15.4 to 16.9 | 391 to 404 |

The worst frame of a flight was 31 to 32 ms where it had been 31 to 118. Over an empty store the crossings waited 107.2
s, 0.09 of them on work nothing waited for.

## The set of present tiles

- **The set was a copy of what the meshes hold, kept by hand at three places, and two more change a mesh without it**: a
  tile dropped as too far, and every mesh emptied at a change of worldspace. Upstream mended a third
  ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598)).
- **By a tour's end 98% of it was tiles no mesh held**, some 67,500 of 68,800.
- **A wait passed 675 to 745 tiles a flight** that the mesh lacked and the set held. They came in 13 to 14 ms later at
  the median and 48 at the most.
- **With the mesh asked, the waits stand on those tiles for about 80 ms more a tour**: 366 to 381 ms on arriving for 287
  to 304, the longest wait and the worst frame unmoved.

## What a job is of, and the delayed ones

- **A post for an agent's new mesh was dropped behind a queued job of the mesh before**, since both were told by agent
  and tile. It stands in the code and was not met in seven flights.
- **Over half the delayed jobs left late behind one due later**, up to 176 ms after their time, as they stood in the
  order posted. As a heap by the time each is due they leave within 10 ms, the worker's own tick.
- **No delayed job was of a tile the mesh lacked**, over four flights. The case stands in the code, so a wait takes such
  a job out of its delay (`JobQueue::flush`).
- After both, six flights: 86 to 129 ms at crossings, the longest wait 17.7, the worst frame 31.9 to 34.8 ms in five and
  109.0 in one. That frame held no long wait or job, and what it was is not known.

## What others do

- **Upstream ordered the queue by need before it ordered it by distance**, until `50f4471750` of April 2024. The wait
  was made for a loading screen ([#5500](https://gitlab.com/OpenMW/openmw/-/issues/5500)), and `e1bed86d7e` moved it to
  every frame after a cell's load. A closed draft narrows both queues to the wait while it lasts
  ([!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517)).
- **A job system's wait runs the job it waits for**:
  [Unreal](https://dev.epicgames.com/documentation/en-us/unreal-engine/tasks-system-references-in-unreal-engine),
  [.NET](https://devblogs.microsoft.com/pfxteam/task-wait-and-inlining/),
  [oneTBB](https://www.intel.com/content/www/us/en/docs/onetbb/developer-guide-api-reference/2023-2/task-group.html).
- **A waiter takes delayed work out of its delay**: the kernel's
  [`flush_delayed_work`](https://docs.kernel.org/core-api/workqueue.html).
- **Delayed work is ordered by the time each is due**: Java's
  [`DelayQueue`](https://docs.oracle.com/en/java/javase/21/docs/api/java.base/java/util/concurrent/DelayQueue.html), the
  kernel's [high-resolution timers](https://docs.kernel.org/timers/hrtimers.html).
- **A container keyed by a shared object is ordered by owner**
  ([`std::owner_less`](https://en.cppreference.com/w/cpp/memory/owner_less)), where an address may come round again.
