#include "filesystem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/common/language/result.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/platform/appendfile.hpp>
#include <components/platform/file.hpp>
#include <components/platform/filestat.hpp>
#include <components/platform/folder.hpp>
#include <components/platform/wholefile.hpp>

#include "entry.hpp"
#include "file.hpp"
#include "filetable.hpp"

namespace Disk {
namespace {
using Common::Doing;
using Common::Stretch;

constexpr std::memory_order relaxed = std::memory_order_relaxed;

/// `entry` as its listing found it: `status()` would ask the system about each entry again, so none is asked for a
/// file.
Entry describe(const std::filesystem::directory_entry& entry) {
    std::error_code failed;
    if (entry.is_regular_file(failed)) {
        return Entry{ .mPath = entry.path(), .mKind = Entry::Kind::File, .mIsLink = entry.is_symlink(failed) };
    }

    const std::filesystem::file_type leadsTo = entry.status(failed).type();
    Entry described{ .mPath = entry.path() };
    if (leadsTo == std::filesystem::file_type::directory) {
        described.mKind = Entry::Kind::Folder;
    } else if (std::filesystem::exists(std::filesystem::file_status(leadsTo))) {
        described.mKind = Entry::Kind::Other;
    }
    // What stands there is not what it leads to: so a junction on Windows is told as well, which is no symbolic link
    // and leads to no file, and one that leads to nothing.
    described.mIsLink = entry.symlink_status(failed).type() != leadsTo;
    return described;
}
} // namespace

Result<void, std::error_code> FileSystem::answer(const std::filesystem::path& path, const std::error_code& failed) {
    if (failed) {
        mFiles.countFailure(path, failed);
        return Err{ failed };
    }
    return {};
}

Result<File, std::error_code> FileSystem::open(const std::filesystem::path& path) {
    Stretch call(Doing::Call, "open");
    const Result<Platform::File::Handle, std::error_code> opened = Platform::File::open(path);
    if (!opened.isOk()) {
        mFiles.countFailure(path, opened.error());
        return Err{ opened.error() };
    }
    FileTable::Row& row = mFiles.rowOf(path);
    call.setSubject(row.mIndex);
    row.mOpens.fetch_add(1, relaxed);
    File file(Platform::File::ScopedHandle(opened.value()), mFiles, row);
    if (const Result<std::uint64_t, std::error_code> size = file.size(); size.isOk()) {
        row.mSize.store(size.value(), relaxed);
    }
    return file;
}

Platform::AppendFile FileSystem::openToAppend(const std::filesystem::path& path, const Platform::AppendStart start) {
    const Stretch call(Doing::Call, "open");
    Platform::AppendFile file = Platform::AppendFile::open(path, start);
    if (file.isOpen()) {
        mFiles.rowOf(path).mOpens.fetch_add(1, relaxed);
    }
    return file;
}

Result<void, Platform::IoError> FileSystem::readInto(
    const std::filesystem::path& path,
    const Result<void, Platform::IoError>& read,
    const std::size_t bytes,
    Stretch& call
) {
    if (!read.isOk()) {
        // A file over its caller's bound is the file's fault and not the disk's.
        if (read.error().mFailure != Platform::IoFailure::TooLarge) {
            mFiles.countFailure(path, read.error().mCode);
        }
        return read;
    }
    FileTable::Row& row = mFiles.rowOf(path);
    row.mOpens.fetch_add(1, relaxed);
    row.mReads.fetch_add(1, relaxed);
    row.mReadBytes.fetch_add(bytes, relaxed);
    row.mSize.store(bytes, relaxed);
    call.setSubject(row.mIndex);
    call.setBytes(bytes);
    return read;
}

Result<void, Platform::IoError> FileSystem::readWhole(
    const std::filesystem::path& path,
    ByteBuffer& into,
    const std::size_t most
) {
    Stretch call(Doing::Call, "read whole");
    const Result<void, Platform::IoError> read = Platform::readWhole(path, into, most);
    return readInto(path, read, into.size(), call);
}

Result<void, Platform::IoError> FileSystem::readWhole(
    const std::filesystem::path& path,
    std::string& into,
    const std::size_t most
) {
    Stretch call(Doing::Call, "read whole");
    const Result<void, Platform::IoError> read = Platform::readWhole(path, into, most);
    return readInto(path, read, into.size(), call);
}

Result<std::string, Platform::IoError> FileSystem::readText(const std::filesystem::path& path) {
    std::string text;
    if (const Result<void, Platform::IoError> read = readWhole(path, text, Platform::sUnbounded); !read.isOk()) {
        return Err{ read.error() };
    }
    std::size_t kept = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (text[at] != '\r' || at + 1 == text.size() || text[at + 1] != '\n') {
            text[kept++] = text[at];
        }
    }
    text.resize(kept);
    return text;
}

Result<void, Platform::IoError> FileSystem::wrote(
    const std::filesystem::path& path,
    const Result<void, Platform::IoError>& written,
    const std::span<const std::span<const std::byte>> parts,
    Stretch& call
) {
    if (!written.isOk()) {
        mFiles.countFailure(path, written.error().mCode);
        return written;
    }
    std::size_t bytes = 0;
    for (const std::span<const std::byte> part : parts) {
        bytes += part.size();
    }
    FileTable::Row& row = mFiles.rowOf(path);
    row.mWrittenBytes.fetch_add(bytes, relaxed);
    row.mSize.store(bytes, relaxed);
    call.setSubject(row.mIndex);
    call.setBytes(bytes);
    return written;
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::span<const std::span<const std::byte>> parts,
    const Platform::Durability durability
) {
    Stretch call(Doing::Call, "write");
    return wrote(path, Platform::writeWhole(path, parts, durability), parts, call);
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::span<const std::span<const std::byte>> parts,
    const Platform::Durability durability,
    const std::filesystem::path& temporaries
) {
    Stretch call(Doing::Call, "write");
    return wrote(path, Platform::writeWhole(path, parts, durability, temporaries), parts, call);
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::span<const std::byte> bytes,
    const Platform::Durability durability
) {
    return writeWhole(path, std::span<const std::span<const std::byte>>(&bytes, 1), durability);
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::string_view text,
    const Platform::Durability durability
) {
    return writeWhole(path, std::as_bytes(std::span(text)), durability);
}

Result<Platform::FileStat, std::error_code> FileSystem::stat(const std::filesystem::path& path) {
    const Stretch call(Doing::Call, "stat");
    const Result<Platform::FileStat, std::error_code> stat = Platform::statOf(path);
    if (!stat.isOk()) {
        mFiles.countFailure(path, stat.error());
    }
    return stat;
}

Entry FileSystem::entryAt(const std::filesystem::path& path) {
    const Stretch call(Doing::Call, "stat");
    std::error_code failed;
    Entry entry = describe(std::filesystem::directory_entry(path, failed));
    if (failed) {
        mFiles.countFailure(path, failed);
    } else if (entry.mKind == Entry::Kind::None) {
        mFiles.countNotThere();
    }
    return entry;
}

Result<std::vector<Entry>, std::error_code> FileSystem::list(const std::filesystem::path& folder) {
    const Stretch call(Doing::Call, "list");
    const Result<std::vector<std::filesystem::directory_entry>, std::error_code> listed = Platform::listFolder(folder);
    if (!listed.isOk()) {
        mFiles.countFailure(folder, listed.error());
        return Err{ listed.error() };
    }
    std::vector<Entry> entries;
    entries.reserve(listed.value().size());
    for (const std::filesystem::directory_entry& entry : listed.value()) {
        entries.push_back(describe(entry));
    }
    return entries;
}

Result<void, std::error_code> FileSystem::makeFolders(const std::filesystem::path& folder) {
    const Stretch call(Doing::Call, "make folders");
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    return answer(folder, failed);
}

Result<void, std::error_code> FileSystem::rename(const std::filesystem::path& from, const std::filesystem::path& to) {
    const Stretch call(Doing::Call, "rename");
    std::error_code failed;
    std::filesystem::rename(from, to, failed);
    return answer(from, failed);
}

Result<void, std::error_code> FileSystem::link(const std::filesystem::path& from, const std::filesystem::path& to) {
    const Stretch call(Doing::Call, "link");
    std::error_code failed;
    std::filesystem::create_hard_link(from, to, failed);
    return answer(from, failed);
}

Result<bool, std::error_code> FileSystem::remove(const std::filesystem::path& path) {
    const Stretch call(Doing::Call, "remove");
    std::error_code failed;
    const bool removed = std::filesystem::remove(path, failed);
    if (const Result<void, std::error_code> answered = answer(path, failed); !answered.isOk()) {
        return Err{ answered.error() };
    }
    return removed;
}

Result<void, std::error_code> FileSystem::removeTree(const std::filesystem::path& folder) {
    const Stretch call(Doing::Call, "remove");
    std::error_code failed;
    std::filesystem::remove_all(folder, failed);
    return answer(folder, failed);
}

Platform::RemovedSome FileSystem::removeSome(const std::filesystem::path& folder, const std::uint32_t most) {
    const Stretch call(Doing::Call, "remove");
    return Platform::removeSome(folder, most);
}

Platform::Partial FileSystem::sweepStalePartial(
    const std::filesystem::path& path,
    const std::filesystem::file_time_type now
) {
    const Stretch call(Doing::Call, "remove");
    return Platform::sweepStalePartial(path, now);
}
} // namespace Disk
