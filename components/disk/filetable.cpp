#include "filetable.hpp"

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <system_error>
#include <vector>

namespace Disk {
namespace {
constexpr std::memory_order relaxed = std::memory_order_relaxed;

bool isNotThere(const std::error_code& error) {
    return error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory;
}
} // namespace

FileTable::FileTable() {
    // Whole from the start, so no frame's open moves the names.
    mByPath.reserve(sFilesMost);
    mBlocks.front() = std::make_unique<Block>();
}

FileTable::~FileTable() {
    assert(mOpenNow.load(relaxed) == 0 && "a file outlives the disk it was opened through");
}

FileTable::Row& FileTable::rowOf(const std::filesystem::path& path) {
    const std::scoped_lock lock(mMutex);
    if (const auto found = mByPath.find(Name(path.native())); found != mByPath.end()) {
        return *found->second;
    }

    const std::size_t at = mUsed.load(relaxed);
    if (at == sFilesMost) {
        return mBlocks.back()->back();
    }
    std::unique_ptr<Block>& block = mBlocks[at / sRowsInABlock];
    if (block == nullptr) {
        block = std::make_unique<Block>();
    }
    Row& row = (*block)[at % sRowsInABlock];
    row.mPath = at + 1 == sFilesMost ? std::filesystem::path("others") : path;
    row.mIndex = static_cast<std::uint32_t>(at);
    mByPath.emplace(Name(row.mPath.native()), &row);
    mUsed.store(at + 1, std::memory_order_release);
    return row;
}

void FileTable::countFailure(Row& row, const std::error_code& error) {
    if (isNotThere(error)) {
        countNotThere();
        return;
    }
    mFailures.fetch_add(1, relaxed);
    row.mFailures.fetch_add(1, relaxed);
}

void FileTable::countFailure(const std::filesystem::path& path, const std::error_code& error) {
    if (isNotThere(error)) {
        countNotThere();
        return;
    }
    countFailure(rowOf(path), error);
}

void FileTable::countNotThere() {
    mNotThere.fetch_add(1, relaxed);
}

void FileTable::countOpened() {
    const std::uint64_t open = mOpenNow.fetch_add(1, relaxed) + 1;
    std::uint64_t most = mOpenMost.load(relaxed);
    while (most < open && !mOpenMost.compare_exchange_weak(most, open, relaxed)) {
    }
}

void FileTable::countClosed() {
    mOpenNow.fetch_sub(1, relaxed);
}

DiskFigures FileTable::read(std::vector<FileFigures>& into) const {
    into.clear();
    const std::size_t used = mUsed.load(std::memory_order_acquire);
    into.reserve(used);
    for (std::size_t at = 0; at < used; ++at) {
        const Row& row = (*mBlocks[at / sRowsInABlock])[at % sRowsInABlock];
        into.push_back(
            { .mSize = row.mSize.load(relaxed),
                .mOpens = row.mOpens.load(relaxed),
                .mReads = row.mReads.load(relaxed),
                .mReadBytes = row.mReadBytes.load(relaxed),
                .mDriveBytes = row.mDriveBytes.load(relaxed),
                .mWrittenBytes = row.mWrittenBytes.load(relaxed),
                .mFailures = row.mFailures.load(relaxed) }
        );
    }
    return { .mNotThere = mNotThere.load(relaxed),
        .mFailures = mFailures.load(relaxed),
        .mOpenNow = mOpenNow.load(relaxed),
        .mOpenMost = mOpenMost.load(relaxed) };
}

const std::filesystem::path& FileTable::pathOf(const std::size_t row) const {
    assert(row < mUsed.load(std::memory_order_acquire) && "a file nobody asked for");
    return (*mBlocks[row / sRowsInABlock])[row % sRowsInABlock].mPath;
}
} // namespace Disk
