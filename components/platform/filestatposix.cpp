#include "filestat.hpp"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <system_error>

#include <sys/stat.h>

namespace Platform
{
    Result<FileStat, std::error_code> statOf(const std::filesystem::path& path)
    {
        struct stat status = {};
        if (::stat(path.c_str(), &status) != 0)
            return Err{ std::error_code(errno, std::generic_category()) };

        const auto sinceEpoch = [](const timespec& time) {
            return std::chrono::seconds(time.tv_sec) + std::chrono::nanoseconds(time.tv_nsec);
        };
        // The time `std::filesystem::last_write_time` answers, which a record of a file is held against.
        const std::chrono::sys_time<std::chrono::nanoseconds> modified(sinceEpoch(status.st_mtim));
        return FileStat{ .mSize = static_cast<std::uint64_t>(status.st_size),
            .mModified = std::chrono::time_point_cast<std::filesystem::file_time_type::duration>(
                std::chrono::file_clock::from_sys(modified)),
            .mChanged = sinceEpoch(status.st_ctim) };
    }
}
