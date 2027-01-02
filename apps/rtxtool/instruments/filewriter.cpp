#include "filewriter.hpp"

#include <mutex>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/appendfile.hpp>
#include <components/threads/threadsystem.hpp>

#include "reportfile.hpp"

namespace RtxTool {
namespace {
Result<void, std::string> append(Disk::FileSystem& disk, const std::filesystem::path& path, const std::string& text) {
    if (!disk.openToAppend(path, Platform::AppendStart::Kept).write(text)) {
        return Err{ "could not add to " + Files::pathToUnicodeString(path) };
    }
    return {};
}
} // namespace

FileWriter::FileWriter(Threads::ThreadSystem& threads, Disk::FileSystem& disk)
    : mDisk(disk) {
    mPending.reserve(sPendingMost);
    mFailures.reserve(sFailuresMost);
    // Started once what it reads stands: begun in the initializer list, it read the queue the lines above
    // were still reserving.
    mWorker
        = threads.start("file writer", Threads::Priority::Normal, [this](const std::stop_token& stop) { serve(stop); });
}

void FileWriter::write(std::filesystem::path path, std::string text, const As as) {
    std::unique_lock lock(mMutex);
    mChanged.wait(lock, [&] { return mPending.size() < sPendingMost; });
    mPending.push_back(Job{ .mPath = std::move(path), .mText = std::move(text), .mAs = as });
    mChanged.notify_all();
}

std::vector<std::string> FileWriter::finish() {
    std::unique_lock lock(mMutex);
    mChanged.wait(lock, [&] { return mPending.empty() && !mWriting; });
    std::vector<std::string> failed = std::move(mFailures);
    mFailures.clear();
    mFailures.reserve(sFailuresMost);
    return failed;
}

void FileWriter::serve(const std::stop_token& stop) {
    std::unique_lock lock(mMutex);
    // A stop asked while writes wait is answered once they are written: the wait ends on the stop only where
    // nothing waits.
    while (mChanged.wait(lock, stop, [&] { return !mPending.empty(); })) {
        const Job job = std::move(mPending.front());
        mPending.erase(mPending.begin());
        mWriting = true;
        lock.unlock();

        const Result<void, std::string> written
            = job.mAs == As::Whole ? writeReport(mDisk, job.mPath, job.mText) : append(mDisk, job.mPath, job.mText);

        lock.lock();
        mWriting = false;
        if (!written.isOk() && mFailures.size() < sFailuresMost) {
            mFailures.push_back(written.error());
        }
        mChanged.notify_all();
    }
}
} // namespace RtxTool
