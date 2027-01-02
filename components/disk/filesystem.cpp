#include "filesystem.hpp"

namespace Disk {
namespace {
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

Result<void, std::error_code> answer(const std::error_code& failed) {
    if (failed) {
        return Err{ failed };
    }
    return {};
}
} // namespace

Result<File, std::error_code> FileSystem::open(const std::filesystem::path& path) {
    Result<Platform::File::Handle, std::error_code> handle = Platform::File::open(path);
    if (!handle.isOk()) {
        return Err{ handle.error() };
    }
    return File(Platform::File::ScopedHandle(handle.value()));
}

Platform::AppendFile FileSystem::openToAppend(const std::filesystem::path& path, const Platform::AppendStart start) {
    return Platform::AppendFile::open(path, start);
}

Result<void, Platform::IoError> FileSystem::readWhole(
    const std::filesystem::path& path,
    ByteBuffer& into,
    const std::size_t most
) {
    return Platform::readWhole(path, into, most);
}

Result<void, Platform::IoError> FileSystem::readWhole(
    const std::filesystem::path& path,
    std::string& into,
    const std::size_t most
) {
    return Platform::readWhole(path, into, most);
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

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::span<const std::span<const std::byte>> parts,
    const Platform::Durability durability
) {
    return Platform::writeWhole(path, parts, durability);
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::span<const std::span<const std::byte>> parts,
    const Platform::Durability durability,
    const std::filesystem::path& temporaries
) {
    return Platform::writeWhole(path, parts, durability, temporaries);
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::span<const std::byte> bytes,
    const Platform::Durability durability
) {
    return Platform::writeWhole(path, bytes, durability);
}

Result<void, Platform::IoError> FileSystem::writeWhole(
    const std::filesystem::path& path,
    const std::string_view text,
    const Platform::Durability durability
) {
    return Platform::writeWhole(path, text, durability);
}

Result<Platform::FileStat, std::error_code> FileSystem::stat(const std::filesystem::path& path) {
    return Platform::statOf(path);
}

Entry FileSystem::entryAt(const std::filesystem::path& path) {
    std::error_code failed;
    return describe(std::filesystem::directory_entry(path, failed));
}

Result<std::vector<Entry>, std::error_code> FileSystem::list(const std::filesystem::path& folder) {
    const Result<std::vector<std::filesystem::directory_entry>, std::error_code> listed = Platform::listFolder(folder);
    if (!listed.isOk()) {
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
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    return answer(failed);
}

Result<void, std::error_code> FileSystem::rename(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code failed;
    std::filesystem::rename(from, to, failed);
    return answer(failed);
}

Result<void, std::error_code> FileSystem::link(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code failed;
    std::filesystem::create_hard_link(from, to, failed);
    return answer(failed);
}

Result<bool, std::error_code> FileSystem::remove(const std::filesystem::path& path) {
    std::error_code failed;
    const bool removed = std::filesystem::remove(path, failed);
    if (failed) {
        return Err{ failed };
    }
    return removed;
}

Result<void, std::error_code> FileSystem::removeTree(const std::filesystem::path& folder) {
    std::error_code failed;
    std::filesystem::remove_all(folder, failed);
    return answer(failed);
}

Platform::RemovedSome FileSystem::removeSome(const std::filesystem::path& folder, const std::uint32_t most) {
    return Platform::removeSome(folder, most);
}

Platform::Partial FileSystem::sweepStalePartial(
    const std::filesystem::path& path,
    const std::filesystem::file_time_type now
) {
    return Platform::sweepStalePartial(path, now);
}
} // namespace Disk
