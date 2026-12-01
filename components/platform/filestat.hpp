#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <system_error>

#include <components/misc/result.hpp>

namespace Platform
{
    /// **What tells a file from the one that stood at its path before, with no read of it**: its size and both its
    /// times, what Git's index trusts a file by ("`st_mtime` and `st_ctime` timestamps … and `st_size`",
    /// [racy-git](https://git-scm.com/docs/racy-git)). A copy or an extraction restores the time a file was written
    /// and cannot restore the time its record changed.
    struct FileStat
    {
        std::uint64_t mSize = 0;
        std::filesystem::file_time_type mModified{};

        /// When the file's record last changed (`st_ctim`, `FILE_BASIC_INFO::ChangeTime`), since the system's own
        /// epoch: compared and digested, never shown.
        std::chrono::nanoseconds mChanged{};

        friend bool operator==(const FileStat&, const FileStat&) = default;
    };

    /// `path`'s stat, following a link to what it names, or the system's error where it has none.
    Result<FileStat, std::error_code> statOf(const std::filesystem::path& path);
}
