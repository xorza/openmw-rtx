#pragma once

#include <cstdint>

namespace Disk {
/// What one file came to since the program started. Only grows, but for its size.
struct FileFigures {
    /// As it was last opened, read whole or written.
    std::uint64_t mSize = 0;

    /// To be read by position, or appended to. A reader that keeps its file opens it once, so many of them are a reader
    /// that does not. A file read whole is none: many models share one shape, and each reads its entry.
    std::uint64_t mOpens = 0;
    std::uint64_t mReads = 0;
    std::uint64_t mReadBytes = 0;

    /// Of those read, what was not in memory and was waited for, where the system says: of reads by position alone.
    std::uint64_t mDriveBytes = 0;
    std::uint64_t mWrittenBytes = 0;
    std::uint64_t mFailures = 0;
};

/// What belongs to no one file.
struct DiskFigures {
    /// Asked for and not there, which is no failure: a game asks whether a file is there by opening it.
    std::uint64_t mNotThere = 0;

    /// Everything else the system refused.
    std::uint64_t mFailures = 0;
    std::uint64_t mOpenNow = 0;
    std::uint64_t mOpenMost = 0;
};
} // namespace Disk
