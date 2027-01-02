#pragma once

#include <components/vitals/flag.hpp>

namespace Disk {
struct DiskUse;
}

namespace Threads {
struct ThreadsUse;
}

namespace Vitals {
class Board;

/// A thread waited over `sWaitMost` for a lock held by one that runs only where nothing else wants a CPU.
inline constexpr Flag sBehindIdle{ .mName = "behind-idle" };

/// A thread waited over `sWaitMost` for a lock while its holder stood at a file.
inline constexpr Flag sBehindDisk{ .mName = "behind-disk" };

/// One file was opened more than `sOpensMost` times: a reader that does not keep it.
inline constexpr Flag sOpenedAgain{ .mName = "opened-again" };

/// Raises what the threads and the files came to over a place or a session, each by the lock's name or the file's.
void raiseUse(Board& board, const Threads::ThreadsUse& threads, const Disk::DiskUse& disk);
} // namespace Vitals
