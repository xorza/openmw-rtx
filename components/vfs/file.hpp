#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

#include <components/files/istreamptr.hpp>
#include <components/misc/result.hpp>
#include <components/platform/filestat.hpp>

namespace VFS
{
    /// What tells a file from the one a name answered before, with no read of it: its own stat, or its archive's with
    /// where the entry stands in it.
    struct FileStat
    {
        Platform::FileStat mFile;
        std::uint64_t mEntryOffset = 0;
        std::uint64_t mEntrySize = 0;

        friend bool operator==(const FileStat&, const FileStat&) = default;
    };

    class File
    {
    public:
        virtual ~File() = default;

        virtual Files::IStreamPtr open() = 0;

        virtual std::filesystem::file_time_type getLastModified() const = 0;

        /// The file's stat. A file that states no more than when it was last written answers that alone.
        virtual Result<FileStat, std::error_code> getStat() const
        {
            return FileStat{ .mFile = Platform::FileStat{ .mModified = getLastModified() } };
        }

        virtual std::string getStem() const = 0;
    };
}
