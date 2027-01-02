#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <vector>

#include <components/common/locking/mutex.hpp>

#include "filefigures.hpp"

namespace Disk {
/// **A row a file, by its path as it was asked for**, made at the first call that found it and never moved: what a
/// `File` counts into with no lock. Past `sFilesMost` all are one, called "others".
class FileTable {
public:
    struct Row {
        std::filesystem::path mPath;
        std::atomic<std::uint64_t> mSize{ 0 };
        std::atomic<std::uint64_t> mOpens{ 0 };
        std::atomic<std::uint64_t> mReads{ 0 };
        std::atomic<std::uint64_t> mReadBytes{ 0 };
        std::atomic<std::uint64_t> mDriveBytes{ 0 };
        std::atomic<std::uint64_t> mWrittenBytes{ 0 };
        std::atomic<std::uint64_t> mFailures{ 0 };

        /// Until the system says it does not know what of this file stands in memory.
        std::atomic<bool> mTellsCached{ true };
        std::uint32_t mIndex = 0;
    };

    static constexpr std::size_t sFilesMost = 65536;

    FileTable();

    /// Every file opened is closed.
    ~FileTable();
    FileTable(const FileTable&) = delete;
    FileTable& operator=(const FileTable&) = delete;

    Row& rowOf(const std::filesystem::path& path);

    /// A call on `row` failed with `error`.
    void countFailure(Row& row, const std::error_code& error);

    /// A call about `path` failed with `error`. What is not there gets no row.
    void countFailure(const std::filesystem::path& path, const std::error_code& error);
    void countNotThere();

    void countOpened();
    void countClosed();

    /// Every row so far, by its index.
    DiskFigures read(std::vector<FileFigures>& into) const;

    const std::filesystem::path& pathOf(std::size_t row) const;

private:
    static constexpr std::size_t sRowsInABlock = 1024;
    using Block = std::array<Row, sRowsInABlock>;
    using Name = std::basic_string_view<std::filesystem::path::value_type>;

    /// One more at a time, under `mMutex`, and read by any thread up to `mUsed`.
    std::array<std::unique_ptr<Block>, sFilesMost / sRowsInABlock> mBlocks;
    std::atomic<std::size_t> mUsed{ 0 };

    std::atomic<std::uint64_t> mNotThere{ 0 };
    std::atomic<std::uint64_t> mFailures{ 0 };
    std::atomic<std::uint64_t> mOpenNow{ 0 };
    std::atomic<std::uint64_t> mOpenMost{ 0 };

    Mutex mMutex{ "files" };

    /// Each by its row's own path.
    std::unordered_map<Name, Row*> mByPath;
};
} // namespace Disk
