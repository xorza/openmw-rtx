# What a wait for the navigator holds — 2026-12-05

What the frame's wait for the navigator's tiles (`AsyncNavMeshUpdater::waitUntilJobsDoneForNotPresentTiles`) is made
of once a changed tile is kept (`2026-12-05-a-crossing-waits-behind-tiles-built-again.md`), and what each of five
changes takes off it. Vanilla's whole tour (`./omw release tour --every=1`) on the desk, the release build at
`712b9f91c9` with that rule, under a trace that was not committed: every job with who ran it and how it ended,
every read of the store, every wait with the tiles it stood on, every job put off by a locked tile. The changes
were switches of one build, a flight each. A flight is 23,754 land frames whatever they take, so a wait is read
from the trace and not from the flight's length, which moves by a second between two flights alike.

## As it is

Six flights over the store itself, which the flights before had filled.

- **The frame waits 72 to 75 times a tour, 1.34 to 1.48 s together**: 57 to 62 of them on arriving by teleport, at
  a leg's start or a room, 1.00 to 1.10 s, none over 39 ms; and 12 to 15 at a crossing in flight, 284 to 385 ms,
  the longest 40 to 101 ms.
- **Half of a wait passes after its last tile came in**, 696 to 754 ms a tour: nothing wakes the wait when a tile
  it stands on is laid in the mesh. It wakes on its own 20 ms tick, or when the worker has been idle for 10 ms with
  no job left, so a wait whose tiles were in after 3 ms lasts 13 to 20, and every longer one a multiple of 20.3.
- **A quarter and more is work nothing waits for**, 402 to 425 ms a tour: the worker takes the nearest job
  whatever it is, by the straight line, and the wait stands on the tiles the mesh lacks within five tiles by the
  sum of the two axes.
- **The rest is the tiles' own work**, 412 to 454 ms: a pass to make the mesh's key, a read, a pass to lay the
  tile, and about 380 builds a flight of tiles the store missed.
- **Those misses are tiles that come out with no mesh**: of 1,883 to 1,889 tiles a flight the store missed, 1,868
  to 1,874 built to nothing (`prepareNavMeshTileData` returning none), 1.05 s of the worker's time, and 13 to 24
  were built to a tile. A tile with no mesh is not written, so the same ones are built on every flight.
- **A job whose tile is locked is put off by the update interval**, 510 to 544 jobs a flight by 250 ms: a tile is
  posted again while its job is at the store's reader, the second job finds the tile locked, and waits out
  `min update interval` with the worker idle. A wait stood on one in two flights of ten, for 79 and 101 ms, in
  frames of 98 and 113; the main tree's 97.6 ms frame at leg 4 is at the same crossing as the second.
- **Held to four processors nothing changes**: 1.36 s of waits as it is, 0.59 and 0.38 s with the changes below.
  The worker's idle priority (`Misc::setCurrentThreadIdlePriority`) is not shown to cost a wait anything here.

## Over an empty store

- **A flight waits 131.6 s**, 606 times, the land legs taking 179.6 s against 52 to 54: 545 waits at a crossing for
  127.0 s, the longest 1.16 s. 96.3 s of it is the builds of the tiles waited for, 17,994 of them; 30.2 s is 6,468
  builds nothing waited for, twelve to a wait; 5.9 s passes after the last tile came in.

## What each change takes off

The switches: the wait is woken when a job ends (`woken`); the mesh's absent tiles before its present ones, each by
the straight line (`absent first`); the tiles a wait would stand on first, by the wait's own test, then every other
job by the straight line as now (`the wait's tiles first`); a job whose tile is locked runs when it is unlocked
(`at unlock`); a tile with no mesh is written as one and read as one, over a copy of the store (`no mesh kept`);
the waiting frame takes the jobs it stands on and runs them itself beside the worker (`the frame helps`); two
workers (`async nav mesh updater threads = 2`).

| over the full store | waits at a crossing a tour, ms | the longest, ms | every wait a tour, ms |
|---|---|---|---|
| as it is, six flights | 284 to 385 | 40.4 to 101.4 | 1343 to 1483 |
| woken | 266 | 78.9 | 743 |
| absent first | 286 | 40.5 | 1333 |
| woken, absent first | 206 | 35.2 | 570 |
| woken, absent first, at unlock | 192 | 35.2 | 568 |
| woken, the wait's tiles first, at unlock | 200 | 33.0 | 558 |
| those and the frame helps | 114 | 22.5 | 349 |
| those and two workers | 123 | 22.7 | 386 |
| those and no mesh kept, the second flight | 97 | 15.6 | 408 |
| those, no mesh kept and the frame helps, two flights | 71, 80 | 14.3, 19.0 | 285, 274 |
| those, no mesh kept and two workers | 89 | 15.6 | 319 |

| over an empty store | waits at a crossing, s | the longest, ms | builds nothing waited for inside them, s |
|---|---|---|---|
| as it is | 127.0 | 1158 | 30.2 |
| woken, absent first | 125.9 | 961 | 24.8 |
| woken, the wait's tiles first, at unlock | 108.3 | 907 | 0.3 |
| woken, absent first, at unlock, the frame helps | 59.3 | 502 | 10.4 |
| woken, the wait's tiles first, at unlock, the frame helps | 58.0 | 470 | 1.4 |
| woken, the wait's tiles first, at unlock, two workers | 43.4 | 487 | 2.4 |

- **The order gains nothing while the wait sleeps through it**: absent first alone leaves the waits where they
  were, and woken alone leaves the work between. Together they leave a wait its own tiles' work and 3 to 5% more.
- **The wait's own test is the order that leaves nothing between**: by the straight line an absent tile outside
  the wait is taken before one inside, 24.8 s of an empty store's waits and 4,735 builds, 4,329 of them the eight
  tiles three along one axis and two along the other; by the wait's test 0.3 s.
- **A wait at a crossing is then 15 ms where it was 24**, and 8 with the tiles of no mesh read as such: about 75
  tiles a wait over every size of actor, each a pass, a read and a pass.
- **A second thread halves what is left, whichever it is**: the frame helping and two workers come to the same
  over the full store. Over an empty one two workers wait less, 43.4 s against 58.0, having built ahead between
  the waits; the process held 1,722 MiB with two against 1,705.
- **One frame of 1.33 s in a helping flight is not the navigator's**: no job ran in it, the frames beside it and
  one of the next flight's stood 100 ms in `present`, and the flight flown again had none over 33 ms.

## What a tile with no mesh is, and the reader's order

- **Every build of a tour that comes to no mesh ends at one place**: all 1,759 of a flight's left `fillPolyMesh`
  where Recast had built its contours and found none, a tile with nothing an actor of that size can stand on. None
  left at an allocation, a rasterization or a setting refused, and no job failed.
- **Recast does not log every failure**: `rcCreateHeightfield` and `rcBuildContours` return false on an allocation
  that failed and write no error (Recast's source as the build fetches it), so a build that returned nothing and
  logged nothing is not shown to have had no mesh.
- **The store's reader in the order it was handed its jobs waits no differently**: with the reader's queue left
  first in, first out, a tour's waits at a crossing were 87 and 83 ms against 89 and 80 with it nearest first, the
  longest 17.0 and 15.3 against 16.5 and 15.6; over an empty store 105.2 s against 108.3.

## As built

The four fixes as `docs/architecture.md` has them, under the same trace: the wait woken by the job that ends; the
jobs of tiles the mesh lacks within the wait's distance taken first, from an index of their own; a job posted while
its tile's job is at work held until that one ends; a tile with no mesh written and read as a tile.

| | waits at a crossing a tour, ms | the longest, ms | every wait a tour, ms |
|---|---|---|---|
| as it was, six flights | 284 to 385 | 40.4 to 101.4 | 1343 to 1483 |
| built, the first flight over the store the release before left | 160 | 33.7 | 590 |
| built, three flights after it | 80 to 92 | 15.4 to 16.9 | 391 to 404 |

| over an empty store | waits at a crossing, s | the longest, ms | work nothing waited for inside them, s |
|---|---|---|---|
| as it was | 127.0 | 1158 | 30.2 |
| built | 107.2 | 930 | 0.09 |

- **The first flight takes the store over and builds its tiles of no mesh once**: every tile asked is linked from
  the folder of the version before, and 1,846 builds come to no mesh and are written; the flights after build 0
  to 11 tiles inside their waits.
- **775 to 897 jobs a flight are held at the post** for a tile whose job is at work, and none is put off by the
  update interval; 10,754 over an empty store.
- **The worst frame of a flight is 31 to 32 ms where it was 31 to 118**, three flights of the tree before the fixes
  and three after, flown in turn: 118.3, 34.2 and 30.6 before, 31.5, 31.0 and 32.2 after, each led by `update`.
  The land's median stood at 2.01, 1.92 and 2.03 ms before and 1.94, 1.89 and 2.04 after, on a desktop that was not
  quiet: the frame thread's cache misses moved between 2.3 and 3.6 thousand million a flight on both, so a flight
  is held against the one beside it and no figure of these is the tree's.

## What the present set holds, and a job the interval delays

The tree as built above, under the trace with two counts added: at every wait, each queued job near the player whose
tile the set of present tiles (`AsyncNavMeshUpdater::mPresentTiles`) holds and the job's own mesh lacks; and every
job the update interval put off. Then the same flights with the wait and the queue's order asking the mesh in place
of the set, a switch of the one build, flown in turn.

- **The set is a copy of what the meshes hold, kept by hand at three places, and two more change a mesh without
  it**: a tile dropped as too far from the player (`processJob`) leaves the mesh and stays in the set, and at a change
  of worldspace every agent is given an empty mesh (`NavMeshManager::updateBounds`) under a set that is keyed by agent
  and tile and never emptied. Upstream mended a third in September 2026, a tile marked empty
  ([!5598](https://gitlab.com/OpenMW/openmw/-/merge_requests/5598): "`markAsEmpty` removes the tile, but that early
  return leaves it in `mPresentTiles`", "so loading can finish before the replacement exists").
- **By a tour's end 98% of the set is tiles no mesh holds**: 68,770 to 68,845 entries at the last wait of four
  flights, 67,505 to 67,574 of them of a tile the agent's mesh lacks. It only grows.
- **A wait misses 675 to 745 tiles a flight**, at 56 or 57 of its arrivals: jobs within the wait's distance whose
  tile the mesh lacks and the set holds, seven in ten of them the default actor's. They came into the mesh 13 to
  14 ms after the wait that passed them at the median and 28 to 48 ms at the most, none later.
- **With the mesh asked the waits stand on those tiles for 80 ms more a tour**:

| a tour, three flights each, flown in turn | the set | the mesh asked |
|---|---|---|
| tiles the waits on arriving stand on | 1,095 to 1,114 | 1,571 to 1,617 |
| waits on arriving, ms | 287 to 304 | 366 to 381 |
| the longest of them, ms | 13.1 to 13.8 | 13.5 to 14.3 |
| tiles the waits at a crossing stand on | 910 to 913 | 1,121 to 1,135 |
| waits at a crossing, ms | 82 to 96 | 85 to 90 |
| the longest of them, ms | 15.2 to 18.0 | 15.4 to 16.1 |
| the worst frame, ms | 29.3 to 34.2 | 30.8 to 33.4 |

- **Built so**, a job told by its mesh when it is queued and the wait reading the jobs (`docs/architecture.md`, "A
  navigator's mesh is asked whether it holds a tile, and nothing beside it keeps count"), three more flights wait
  353 to 377 ms on arriving, on 1,477 to 1,575 tiles and 14.6 ms at the longest, and 88 to 110 ms at a crossing, on
  1,113 to 1,374 tiles and 16.9 ms at the longest, with the worst frame at 31.5 to 35.8 ms. Over an empty store the
  waits at a crossing are 108.5 s against 107.2 and those on arriving 3.95 s on 1,592 tiles against 3.13 s on 1,178.
- **No job the interval delayed was of a tile the mesh lacks**: 115 to 130 jobs a flight were put off by
  `min update interval`, every one an update of a tile the mesh held. The case stands in the code: an update of a
  tile whose last update was taken within the interval and left it out of the mesh is counted by the wait and is no
  worker's until it is due. Upstream's test of a wait over such a tile sets the interval to nought
  (`wait_requires_rebuilt_tile`), and its merge request says why: "the existing 250 ms update interval can delay
  them". The wait now takes such a job out of its delay (`JobQueue::flush`), and flushed none in four flights.
- **No post was dropped behind a job of the mesh before**: jobs are told apart by agent and tile (`mPushed`), so a
  tile posted for a new mesh is dropped while a job of the old one is queued. None of four flights' was.
- **Recast's own tile cache answers from what it has left to do**: `dtTileCache::update` reports `upToDate` as no
  request and no rebuild pending, and keeps no record of what the mesh holds beside the mesh.
- **A waiter takes delayed work out of its delay**: the kernel's `flush_delayed_work`, "Delayed timer is cancelled
  and the pending work is queued for immediate execution"
  ([kernel.org](https://docs.kernel.org/core-api/workqueue.html)); a debounced function's `flush`, "to immediately
  invoke them" ([lodash](https://lodash.com/docs/4.17.15#debounce)).

## A post behind a job of the mesh before, and a delayed job behind one due later

The tree with the mesh asked, under the trace with two more counts: every post dropped because a job is queued for
its agent and tile, where that job is of another mesh than the one posted for; and every delayed job with the time
it was due and the time it left the delay. Two flights over the store and one over an empty store.

- **What a job is of is told by agent and tile, and an agent's mesh is replaced under that**: the updater keeps its
  queued tiles (`mPushed`), the tiles at work, the held jobs and the last updates by agent and tile. An agent is
  given a new mesh at a change of worldspace (`NavMeshManager::updateBounds`) and when its last actor left and
  another of its size comes (`NavMeshManager::reset`, `addAgent`), and upstream's manager tells the updater of
  neither. A job of the mesh before is then queued under the same agent and tile, the post for the new mesh is
  dropped as a job posted twice, and the job ends with no tile, its mesh being gone (`processJob`). The tile is
  posted again only when the recast meshes or the player's tile next change.
- **No post of seven traced flights was dropped so**, one of them over an empty store, where 274,563 jobs ran: it
  takes a job still queued for the same tile coordinates when the mesh goes.
- **Over half the delayed jobs leave their delay late behind one due later**: of 113 and 119 jobs the update
  interval delayed in a flight, 61 and 68 left after their time because a job posted before them was due later, by
  1.5 and 2.5 ms at the median and 157 and 176 ms at the most, 1.0 and 1.7 s over the flight. The delayed jobs stand
  in the order they were posted (`JobQueue::mDelayed`), only the first is asked whether it is due, and a job's time
  is its tile's last update's and not the post's. No job was delayed over the empty store.
- **Built so**, the jobs kept by the mesh's tile and the delayed ones as a heap by the time each is due
  (`docs/architecture.md`, "A navigator job is of a mesh's tile", "The navigator's delayed jobs are a heap by the
  time each is due"), six more flights: a delayed job leaves 1.2 to 4.3 ms after its time at the median and 8.2 to
  10.0 ms at the most, the worker's own tick, where it left up to 158 and 178 ms after; the waits at a crossing are
  86 to 129 ms a tour, 15.0 to 17.7 ms at the longest, and those on arriving 321 to 399 ms, 13.7 to 16.1 ms at the
  longest. The worst frame is 31.9 to 34.8 ms in five flights and 109.0 ms in one, led by `update` with no wait
  over 15.0 ms, no job over 12.6 ms and no round of posts over 0.2 ms in that flight, so none of the three; its leg
  flown alone four times was 18.9 to 21.5 ms at the worst, and what the frame was is not known.
- **A container keyed by a shared object is ordered by owner**: `std::owner_less` "is the preferred comparison
  predicate when building associative containers with `std::weak_ptr` as keys", and two pointers "compare
  equivalent only if they are both empty or if they share ownership"
  ([cppreference](https://en.cppreference.com/w/cpp/memory/owner_less)). A key that holds the weak pointer holds
  the owner's identity for as long as the key stands, where an address or a number may come round again.
- **A queue of delayed work is ordered by the time each is due**: Java's `DelayQueue`, whose head "is the element
  with the earliest expiration time"
  ([Oracle](https://docs.oracle.com/en/java/javase/21/docs/api/java.base/java/util/concurrent/DelayQueue.html)); the
  kernel's high-resolution timers, "the red black tree as the basic data structure ... solely used
  for time sorted ordering" ([kernel.org](https://docs.kernel.org/timers/hrtimers.html)).

## What the code was and what others do

- **Upstream's queue was ordered by need before it was ordered by distance**: until `50f4471750` of 2024-04-06,
  "Use R-tree for dynamic priority of navmesh async job", a job's priority was a job back from the database first,
  then its process time, its change type with a tile to add before one to update, its tries, and its distance to
  the player by the sum of the axes. The R-tree kept the distance, by the straight line, and nothing else.
- **The wait was made for a loading screen**: "let player into a scene only when there is enough navmesh tiles to
  be used by nearby actors. Need to keep loading screen when it's already present"
  ([#5500](https://gitlab.com/OpenMW/openmw/-/issues/5500), `7a51d0db18` of 2021-05-05), its tick the progress
  bar's. `e1bed86d7e` moved it to once a frame after a cell's load, a crossing among them.
- **Upstream's own draft narrows both queues to the wait while it lasts**
  ([!5517](https://gitlab.com/OpenMW/openmw/-/merge_requests/5517), closed unmerged 2026-08-19): "Cold transitions
  waited on unrelated navmesh jobs". The wait hands the worker and the reader a filter, the tiles of the waited
  agents within the distance, which they serve alone until it ends.
- **A job system's wait runs the job it waits for**: Unreal's `Wait` "tries to retract the task and execute it
  in-place, if failed - blocks until the task is completed by another thread"
  ([Epic](https://dev.epicgames.com/documentation/en-us/unreal-engine/tasks-system-references-in-unreal-engine));
  .NET's `Task.Wait` runs an unstarted task on the waiting thread
  ([Toub](https://devblogs.microsoft.com/pfxteam/task-wait-and-inlining/)); oneTBB's `task_group::wait` runs
  tasks on the calling thread, unrelated ones too
  ([Intel](https://www.intel.com/content/www/us/en/docs/onetbb/developer-guide-api-reference/2023-2/task-group.html)).
- **A waiter on a condition is woken by whoever changes it**: "the thread that intends to modify the shared
  variable must ... call `notify_one` or `notify_all`"
  ([cppreference](https://en.cppreference.com/w/cpp/thread/condition_variable)).
- **An actor with no tile under it walks the path grid** (`MWMechanics::PathFinder::buildPath`), as before the
  navigator. Unreal's invokers build tiles round an actor as it moves
  ([Epic](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-navigation-invokers-in-unreal-engine)),
  and its users meet a path to where no tile is yet as one that fails
  ([forum](https://forums.unrealengine.com/t/ai-not-moving-outside-its-invoked-nav-mesh-radius/48478)). Whether its
  game thread ever waits for a tile, and how it orders the pending ones, was not found: its source was not read.
