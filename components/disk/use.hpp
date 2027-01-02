#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "filefigures.hpp"

namespace Disk {
class FileSystem;

struct FileUse {
    /// The file's bare name: what says it goes into logs that are shown to others.
    std::string mName;
    FileFigures mFigures;
};

/// What the files came to over a stretch of time.
struct DiskUse {
    static constexpr std::size_t sNamedMost = 10;

    /// How many files anything was done with.
    std::size_t mFiles = 0;

    /// All of them together.
    FileFigures mAll;
    std::uint64_t mNotThere = 0;
    std::uint64_t mFailures = 0;

    /// At the end of it, and the most at once since the program started.
    std::uint64_t mOpenNow = 0;
    std::uint64_t mOpenMost = 0;

    /// `sNamedMost` of each at the most: those read by the most bytes, those opened more than once, the most often
    /// first, and those the system refused something of.
    std::vector<FileUse> mMostRead;
    std::vector<FileUse> mOpenedAgain;
    std::vector<FileUse> mRefused;

    /// What was read, the files read and opened the most, and what was refused: a line each, naming `most`, and no line
    /// where nothing of it happened.
    std::string describe(std::size_t most) const;
};

/// **Reads what the files came to since it last did.** One a reader of the figures, as each keeps what it read last.
class DiskReader {
public:
    explicit DiskReader(const FileSystem& disk)
        : mDisk(disk) {}

    DiskUse take();

private:
    const FileSystem& mDisk;
    DiskFigures mBefore;
    std::vector<FileFigures> mFilesBefore;
};
} // namespace Disk
