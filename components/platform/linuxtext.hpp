#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "process.hpp"

/// Text the Linux kernel writes about a process and its machine, read on every system: what reads
/// it from the kernel is Linux's own (`processlinux.cpp`), and what it says is plain text a test
/// on any machine can hand it.
namespace Platform::LinuxText {
/// The share of a process's anonymous memory that stands on huge pages, from the memory rollup
/// as `/proc/<pid>/smaps_rollup` writes it: transparent ones (`AnonHugePages`) over `Anonymous`,
/// and reserved ones (`Private_Hugetlb`), which `Anonymous` leaves out, on both sides. **What
/// the kernel gave, and not what was asked**: a tunable glibc does not know, a mode of `never`
/// or memory too broken up for a huge page all leave the share low. Nothing where the rollup
/// names no anonymous memory, or a field is not a number of kilobytes.
std::optional<float> hugePageShare(std::string_view rollup);

/// The CPUs a Linux CPU list names — `0-7,16-19`, as sysfs writes it with its line break — in
/// the list's order, or nothing where the text is not one. A number past the kernel's own limit
/// of 8192 CPUs is not one either, so a range cannot ask for billions of entries.
std::optional<std::vector<std::uint32_t>> parseCpuList(std::string_view text);

/// How many times the kernel stalled an allocation to compact memory, from its counters as
/// `/proc/vmstat` writes them (`compact_stall`), or nothing where they name none.
std::optional<std::uint64_t> compactionStalls(std::string_view vmstat);

/// What the kernel swapped in and out, from its counters as `/proc/vmstat` writes them (`pswpin`, `pswpout`), in
/// pages, or nothing where either is missing or not a number.
struct SwappedPages {
    std::uint64_t mIn = 0;
    std::uint64_t mOut = 0;

    bool operator==(const SwappedPages&) const = default;
};

std::optional<SwappedPages> swappedPages(std::string_view vmstat);

/// How long tasks stood stalled on one resource, from its pressure file as `/proc/pressure/memory` and
/// `/proc/pressure/io` write it: the `total=` of its `some` line, at least one task stalled, and of its `full`
/// line, every task that could run stalled, in microseconds. Nothing where either line or its total is missing
/// or not a number.
struct PressureStalls {
    std::chrono::microseconds mSome{};
    std::chrono::microseconds mFull{};

    bool operator==(const PressureStalls&) const = default;
};

std::optional<PressureStalls> pressureStalls(std::string_view pressure);

/// Its `some` line alone, where the whole machine's `full` says nothing: of `/proc/pressure/cpu`, which an older kernel
/// writes without one.
std::optional<std::chrono::microseconds> pressureSome(std::string_view pressure);

/// What one folder of `/sys/class/power_supply` says of itself, each word as the kernel wrote it and empty where it
/// wrote none.
struct PowerSupply {
    std::string mType;
    std::string mScope;
    std::string mOnline;
};

/// Whether the machine runs from its battery: it has one, and no supply that is not one is online. What belongs to a
/// device, as a mouse's battery does, is no supply of the machine's. Nothing for a machine without a battery.
std::optional<bool> onBattery(std::span<const PowerSupply> supplies);

/// Whether `platform_profile` names one that trades speed for power, heat or noise.
bool isHeldBack(std::string_view profile);

/// What a process's read and write calls moved and what of it reached storage, from its I/O accounting as
/// `/proc/<pid>/io` writes it: the calls' four (`rchar`, `wchar`, `syscr`, `syscw`) and the storage's two
/// (`read_bytes`, `write_bytes`), each nothing where one of its fields is missing or not a number, as a kernel
/// built with one accounting and not the other leaves them.
struct IoCounts {
    std::optional<Process::Usage::Calls> mCalls;
    std::optional<Process::Usage::Storage> mStorage;

    bool operator==(const IoCounts&) const = default;
};

IoCounts ioCounts(std::string_view io);

/// The bytes the kernel estimates it can hand out without swapping, from `/proc/meminfo`
/// (`MemAvailable`, in kilobytes), or nothing where it names none.
std::optional<std::uint64_t> availableMemory(std::string_view meminfo);

/// The bytes of files' pages on the kernel's lists, from `/proc/meminfo` (`Active(file)` and `Inactive(file)`,
/// in kilobytes), or nothing where it names either not.
std::optional<std::uint64_t> fileCache(std::string_view meminfo);

/// `room` less what of the process is in swap, from its status (`VmSwap`): the memory is the process's to take
/// back, and the kernel counts it as room once it freed it by swapping it out, in the system's figure and in a
/// cgroup's alike, so it comes off the least of them once. `room` where the status names no swap.
std::uint64_t lessSwap(std::uint64_t room, std::string_view status);

/// What a process holds of the system's memory, from its status as `/proc/<pid>/status` writes it: its anonymous
/// memory resident (`RssAnon`) and swapped out (`VmSwap`), and every resident page now and at the most (`VmRSS`,
/// `VmHWM`), in bytes, or nothing where a field is missing or not a number of kilobytes.
std::optional<Process::MemoryHeld> memoryHeld(std::string_view status);

/// The process's cgroup v2, from `/proc/self/cgroup` (its `0::` line), as a path under the cgroup
/// file system's root, `/` for the root itself; nothing where it is in no v2 group.
std::optional<std::string_view> unifiedCgroup(std::string_view cgroup);

/// The cgroup above `group`, a path as `unifiedCgroup` answers it: `/a` above `/a/b`, the root `/` above `/a`,
/// and nothing above the root, so a walk from a group to nothing visits the root last.
std::optional<std::string_view> cgroupParent(std::string_view group);

/// The bytes a cgroup v2 file states, `memory.max`, `memory.high` or `memory.current`, one number and a line
/// break: nothing where it says `max`, no limit, or is not a number.
std::optional<std::uint64_t> cgroupBytes(std::string_view text);

/// The bytes of a cgroup's memory that are pages of files, from its `memory.stat` (`inactive_file` and
/// `active_file`): what the kernel reclaims before the group meets a limit, and what `MemAvailable` counts as
/// the system's to give. Nought for a field the text does not name or that is not a number.
std::uint64_t cgroupFileBytes(std::string_view stat);

/// The room a cgroup leaves under `limit`, the least of its `memory.high`, past which the kernel throttles it,
/// and its `memory.max`: the limit less what it holds (`current`) that is not pages of files (`fileBytes`).
/// **File pages are room**: a process that reads its content through the page cache fills its group with them,
/// and counted as taken they shrank the caches for memory the kernel gives back on the first ask.
constexpr std::uint64_t cgroupRoom(std::uint64_t limit, std::uint64_t current, std::uint64_t fileBytes) {
    const std::uint64_t held = current - (fileBytes < current ? fileBytes : current);
    return limit - (held < limit ? held : limit);
}

/// One DRM client as one of its open files states it: the kernel's number for the client, `drm-client-id`, which
/// every file that shares or duplicates it states too, and what it holds.
struct DriverClient {
    std::uint64_t mId = 0;
    Process::DriverMemory mMemory;

    bool operator==(const DriverClient& other) const = default;
};

/// The DRM client an open file is, from its information as `/proc/<pid>/fdinfo/<fd>` writes it
/// (`drm-usage-stats`): its `drm-client-id`, and its `drm-total-` and `drm-resident-` sizes for `vram` and `gtt`
/// and `drm-resident-cpu`, each a number with no unit, `KiB` or `MiB`. Nothing where the file names no
/// `drm-driver`, a file that is no DRM client, or no `drm-client-id`, which tells a client from its duplicates; a
/// region it does not name is nought, and a size or an id that is not a number is nothing.
std::optional<DriverClient> driverClient(std::string_view fdinfo);

/// What a process's `/proc/<pid>/stat` states of whether it stands and which process it is.
struct ProcessStat {
    /// Its state's letter: `Z` a zombie, `X` dead, any other a process that runs or waits.
    char mState = 0;

    /// The process that started it, or the one that took it over when that one ended (`ppid`).
    std::uint32_t mParent = 0;

    /// Its threads, the first one included while it stands as a zombie (`num_threads`).
    std::uint32_t mThreads = 0;

    /// When it started, in clock ticks after the boot (`starttime`): what tells it from a process that takes its
    /// id after it ends.
    std::uint64_t mStartTicks = 0;

    bool operator==(const ProcessStat& other) const = default;
};

/// A process as its `stat` states it, read past its name, which may hold any character and ends at the last
/// parenthesis: the state, the fourth field, the twentieth and the twenty-second (`proc_pid_stat(5)`). Nothing
/// where the text names no name, or stops before the start time, or a field read is not a number.
std::optional<ProcessStat> processStat(std::string_view stat) noexcept;

/// The process that traces one, off its `/proc/<pid>/status` (`TracerPid`): nought where none does, and nothing
/// where the text does not say.
std::optional<std::uint32_t> tracerPid(std::string_view status);

/// The PCI id a device's sysfs file states, `vendor` or `device`: four hexadecimal digits after
/// `0x` and a line break, as the kernel writes them, or nothing where the text is not one.
std::optional<std::uint16_t> pciId(std::string_view text);
} // namespace Platform::LinuxText
