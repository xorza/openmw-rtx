#include "memory.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

#include <components/misc/windows.hpp>

// After the tree's Windows header, whose declarations the SDK's header below assumes.
#include <psapi.h>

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

    std::optional<std::uint64_t> fileCache()
    {
        PERFORMANCE_INFORMATION performance{};
        performance.cb = sizeof(performance);
        if (!GetPerformanceInfo(&performance, sizeof(performance)))
            return std::nullopt;
        return std::uint64_t{ performance.SystemCache } * std::uint64_t{ performance.PageSize };
    }
}
