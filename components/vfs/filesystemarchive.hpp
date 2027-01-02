#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "archive.hpp"
#include "file.hpp"

namespace Disk {
class FileSystem;
}

namespace Loading {
class Listener;
}

namespace VFS {

class FileSystemArchiveFile : public File {
public:
    FileSystemArchiveFile(Disk::FileSystem& disk, std::filesystem::path path);

    Files::IStreamPtr open() override;

    std::filesystem::file_time_type getLastModified() const override;

    Result<FileStat, std::error_code> getStat() const override;

    std::string getStem() const override;

private:
    Disk::FileSystem& mDisk;
    std::filesystem::path mPath;
};

class FileSystemArchive : public Archive {
public:
    /// @param listener Gets the progress for every file found.
    /// @param ignoredNames File names skipped while indexing, compared case-insensitively; a name ending in '/'
    /// names a directory, which is skipped with everything under it.
    FileSystemArchive(
        Disk::FileSystem& disk,
        std::filesystem::path path,
        const std::vector<std::string>& ignoredNames,
        Loading::Listener* listener = nullptr
    );

    void listResources(FileMap& out) override;

    bool contains(Path::NormalizedView file) const override;

    std::string getDescription() const override;

private:
    /// What one walk of the folders is made with.
    struct Walk {
        Disk::FileSystem& mDisk;
        const std::vector<std::string>& mIgnoredNames;
        Loading::Listener* mListener;
        std::size_t mPrefix = 0;

        /// The folders the walk stands in, from the archive's own.
        std::vector<std::filesystem::path> mFolders;
    };

    void index(Walk& walk, const std::filesystem::path& folder);
    void indexFile(const Walk& walk, const std::filesystem::path& file);

    std::map<VFS::Path::Normalized, FileSystemArchiveFile, std::less<>> mIndex;
    std::filesystem::path mPath;
};

} // namespace VFS
