#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "archive.hpp"
#include "file.hpp"

namespace Loading
{
    class Listener;
}

namespace VFS
{

    class FileSystemArchiveFile : public File
    {
    public:
        explicit FileSystemArchiveFile(std::filesystem::path path);

        Files::IStreamPtr open() override;

        std::filesystem::file_time_type getLastModified() const override;

        Result<FileStat, std::error_code> getStat() const override;

        std::string getStem() const override;

    private:
        std::filesystem::path mPath;
    };

    class FileSystemArchive : public Archive
    {
    public:
        /// @param listener Gets the progress for every file found.
        /// @param ignoredNames File names skipped while indexing, compared case-insensitively; a name ending in '/'
        /// names a directory, which is skipped with everything under it.
        FileSystemArchive(std::filesystem::path path, const std::vector<std::string>& ignoredNames,
            Loading::Listener* listener = nullptr);

        void listResources(FileMap& out) override;

        bool contains(Path::NormalizedView file) const override;

        std::string getDescription() const override;

    private:
        std::map<VFS::Path::Normalized, FileSystemArchiveFile, std::less<>> mIndex;
        std::filesystem::path mPath;
    };

}
