#include "memory.hpp"

#include <algorithm>
#include <cstdint>

#include <components/misc/windows.hpp>

namespace Platform
{
    Result<std::uint64_t, MemoryUnread> availableMemory()
    {
        MEMORYSTATUSEX status{};
        status.dwLength = sizeof(status);
        if (!GlobalMemoryStatusEx(&status))
            return Err{ MemoryUnread::Failed };
        return std::min<std::uint64_t>(status.ullAvailPhys, status.ullAvailPageFile);
    }
}
