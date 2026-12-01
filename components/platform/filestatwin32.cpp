#include "filestat.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <system_error>

#include <components/misc/windows.hpp>

namespace Platform
{
    Result<FileStat, std::error_code> statOf(const std::filesystem::path& path)
    {
        // Its attributes alone, shared with every other use of it, and a folder's as a file's.
        const HANDLE handle
            = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return Err{ std::error_code(static_cast<std::int32_t>(GetLastError()), std::system_category()) };

        FILE_BASIC_INFO basic = {};
        LARGE_INTEGER size = {};
        const bool read = GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, sizeof(basic)) != 0
            && GetFileSizeEx(handle, &size) != 0;
        const DWORD failed = read ? ERROR_SUCCESS : GetLastError();
        CloseHandle(handle);
        if (!read)
            return Err{ std::error_code(static_cast<std::int32_t>(failed), std::system_category()) };

        // Both times are counts of a hundred nanoseconds since 1601, which is the file clock's own tick and epoch
        // here, so the time written is the one `std::filesystem::last_write_time` answers.
        return FileStat{ .mSize = static_cast<std::uint64_t>(size.QuadPart),
            .mModified
            = std::filesystem::file_time_type(std::filesystem::file_time_type::duration(basic.LastWriteTime.QuadPart)),
            .mChanged = std::chrono::nanoseconds(basic.ChangeTime.QuadPart * 100) };
    }
}
