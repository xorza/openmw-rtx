#include "memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "kernelfilelinux.hpp"
#include "linuxtext.hpp"

namespace Platform
{
    Result<std::uint64_t, MemoryUnread> availableMemory()
    {
        // Each file is under a page, and 64 KiB is the largest page x86-64 and arm64 have.
        std::array<char, 65536> buffer{};
        constexpr const char* meminfoPath = "/proc/meminfo";
        const std::optional<std::string_view> meminfo = KernelFile::read(meminfoPath, buffer);
        if (!meminfo.has_value())
        {
            // A system with no such file states nothing; one that has it and would not read it failed this once.
            std::error_code failed;
            return Err{ std::filesystem::exists(meminfoPath, failed) ? MemoryUnread::Failed : MemoryUnread::Unstated };
        }
        const std::optional<std::uint64_t> stated = LinuxText::availableMemory(*meminfo);
        if (!stated.has_value())
            return Err{ MemoryUnread::Unstated };
        std::uint64_t least = *stated;

        // **Every cgroup from the process's own up to the root, the root among them**, as each caps what the groups
        // under it hold: the room is the least any of them leaves, under the lower of its two limits and with its
        // pages of files counted as room (`LinuxText::cgroupRoom`). The root of the machine states no limit; the
        // root a cgroup namespace shows a process is its container's group, whose `memory.max` is the one cap it
        // has.
        const std::optional<std::string_view> listed = KernelFile::read("/proc/self/cgroup", buffer);
        const std::optional<std::string_view> unified
            = listed.has_value() ? LinuxText::unifiedCgroup(*listed) : std::nullopt;
        // Copied out of the buffer the groups' files are then read into.
        const std::string own(unified.value_or(std::string_view()));
        for (std::optional<std::string_view> group
            = unified.has_value() ? std::optional<std::string_view>(own) : std::nullopt;
            group.has_value(); group = LinuxText::cgroupParent(*group))
        {
            const std::string folder = "/sys/fs/cgroup" + std::string(*group == "/" ? std::string_view() : *group);
            const auto bytesOf = [&](const char* const file) -> std::optional<std::uint64_t> {
                const std::optional<std::string_view> text = KernelFile::read((folder + file).c_str(), buffer);
                return text.has_value() ? LinuxText::cgroupBytes(*text) : std::nullopt;
            };
            const std::optional<std::uint64_t> most = bytesOf("/memory.max");
            const std::optional<std::uint64_t> high = bytesOf("/memory.high");
            const std::optional<std::uint64_t> current = bytesOf("/memory.current");
            if ((most.has_value() || high.has_value()) && current.has_value())
            {
                constexpr std::uint64_t unlimited = std::numeric_limits<std::uint64_t>::max();
                const std::optional<std::string_view> stat
                    = KernelFile::read((folder + "/memory.stat").c_str(), buffer);
                const std::uint64_t fileBytes = stat.has_value() ? LinuxText::cgroupFileBytes(*stat) : 0;
                least = std::min(least,
                    LinuxText::cgroupRoom(
                        std::min(most.value_or(unlimited), high.value_or(unlimited)), *current, fileBytes));
            }
        }

        const std::optional<std::string_view> status = KernelFile::read("/proc/self/status", buffer);
        return LinuxText::lessSwap(least, status.value_or(std::string_view()));
    }

    std::optional<std::uint64_t> fileCache()
    {
        std::array<char, 65536> buffer{};
        const std::optional<std::string_view> meminfo = KernelFile::read("/proc/meminfo", buffer);
        return meminfo.has_value() ? LinuxText::fileCache(*meminfo) : std::nullopt;
    }
}
