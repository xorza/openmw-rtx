#include "filesystemarchive.hpp"

#include <algorithm>
#include <filesystem>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/constrainedfilestream.hpp>
#include <components/files/conversion.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

#include "pathutil.hpp"

namespace VFS {
namespace {
bool isIgnored(const Disk::Entry& entry, const std::vector<std::string>& ignoredNames) {
    const std::string name = Files::pathToUnicodeString(entry.mPath.filename());
    return std::ranges::any_of(ignoredNames, [&](std::string_view ignoredName) {
        const bool directory = ignoredName.ends_with('/');
        if (directory) {
            ignoredName.remove_suffix(1);
        }
        return Common::ciEqual(name, ignoredName) && (entry.mKind == Disk::Entry::Kind::Folder) == directory;
    });
}
} // namespace

FileSystemArchive::FileSystemArchive(
    Disk::FileSystem& disk,
    std::filesystem::path path,
    const std::vector<std::string>& ignoredNames,
    Loading::Listener* listener
)
    : mPath(std::move(path)) {
    const auto str = mPath.u8string();
    std::size_t prefix = str.size();

    if (prefix > 0 && str[prefix - 1] != '\\' && str[prefix - 1] != '/') {
        ++prefix;
    }

    Walk walk{ .mDisk = disk, .mIgnoredNames = ignoredNames, .mListener = listener, .mPrefix = prefix, .mFolders = {} };
    index(walk, mPath);
}

// As deep as the folders are, since a link back to one the walk stands in is refused.
// NOLINTNEXTLINE(misc-no-recursion)
void FileSystemArchive::index(Walk& walk, const std::filesystem::path& folder) {
    const Result<std::vector<Disk::Entry>, std::error_code> entries = walk.mDisk.list(folder);
    if (!entries.isOk()) {
        throw std::runtime_error(
            "Failed to list \"" + Files::pathToUnicodeString(folder) + "\": " + entries.error().message()
        );
    }

    walk.mFolders.push_back(folder);
    for (const Disk::Entry& entry : entries.value()) {
        if (isIgnored(entry, walk.mIgnoredNames)) {
            Log(Debug::Verbose) << "Ignoring " << entry.mPath;
        } else if (entry.mKind != Disk::Entry::Kind::Folder) {
            indexFile(walk, entry.mPath);
        } else {
            std::error_code failed;
            if (entry.mIsLink && std::ranges::any_of(walk.mFolders, [&](const std::filesystem::path& above) {
                    return std::filesystem::equivalent(above, entry.mPath, failed);
                })) {
                throw std::runtime_error(
                    "\"" + Files::pathToUnicodeString(entry.mPath) + "\" links back to a folder it stands in"
                );
            }
            index(walk, entry.mPath);
        }
    }
    walk.mFolders.pop_back();
}

void FileSystemArchive::indexFile(const Walk& walk, const std::filesystem::path& file) {
    const std::string proper = Files::pathToUnicodeString(file);
    VFS::Path::Normalized searchable(std::string_view{ proper }.substr(walk.mPrefix));

    const auto inserted = mIndex.emplace(std::move(searchable), FileSystemArchiveFile(walk.mDisk, file));
    if (!inserted.second) {
        Log(Debug::Warning) << "Found duplicate file for '" << proper
                            << "', please check your file system for two files with the same name in different cases.";
    }

    if (walk.mListener != nullptr) {
        walk.mListener->increaseProgress();
    }
}

void FileSystemArchive::listResources(FileMap& out) {
    for (auto& [k, v] : mIndex) {
        out[k] = &v;
    }
}

bool FileSystemArchive::contains(Path::NormalizedView file) const {
    return mIndex.contains(file);
}

std::string FileSystemArchive::getDescription() const {
    return "DIR: " + Files::pathToUnicodeString(mPath);
}

// ----------------------------------------------------------------------------------

FileSystemArchiveFile::FileSystemArchiveFile(Disk::FileSystem& disk, std::filesystem::path path)
    : mDisk(disk)
    , mPath(std::move(path)) {}

Files::IStreamPtr FileSystemArchiveFile::open() {
    return Files::openConstrainedFileStream(mDisk, mPath);
}

std::filesystem::file_time_type FileSystemArchiveFile::getLastModified() const {
    const Result<Platform::FileStat, std::error_code> stat = mDisk.stat(mPath);
    if (!stat.isOk()) {
        throw std::filesystem::filesystem_error("a file's time could not be asked", mPath, stat.error());
    }
    return stat.value().mModified;
}

Result<FileStat, std::error_code> FileSystemArchiveFile::getStat() const {
    const Result<Platform::FileStat, std::error_code> stat = mDisk.stat(mPath);
    if (!stat.isOk()) {
        return Err{ stat.error() };
    }
    return FileStat{ .mFile = stat.value() };
}

std::string FileSystemArchiveFile::getStem() const {
    return Files::pathToUnicodeString(mPath.stem());
}

} // namespace VFS
