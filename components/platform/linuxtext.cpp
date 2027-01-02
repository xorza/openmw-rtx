#include "linuxtext.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <system_error>
#include <utility>

namespace Platform::LinuxText {
namespace {
/// What follows `field` on the first line of `text` that begins with it, to the line's end, or nothing
/// where no line does.
std::optional<std::string_view> lineAfter(std::string_view text, std::string_view field) {
    for (std::string_view rest = text; !rest.empty();) {
        const std::size_t end = rest.find('\n');
        const std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        if (line.starts_with(field)) {
            return line.substr(field.size());
        }
    }
    return std::nullopt;
}

/// The bytes a field of the kernel's `<name>:  <number> kB` lines states, or nothing where no line names
/// it, or its value is not a number of kilobytes.
std::optional<std::uint64_t> kilobytesField(std::string_view text, std::string_view field) {
    std::optional<std::string_view> line = lineAfter(text, field);
    if (!line.has_value()) {
        return std::nullopt;
    }
    line->remove_prefix(std::min(line->find_first_not_of(" \t"), line->size()));
    std::uint64_t kilobytes = 0;
    const std::from_chars_result read = std::from_chars(line->data(), line->data() + line->size(), kilobytes);
    if (read.ec != std::errc{} || std::string_view(read.ptr, line->data() + line->size()) != " kB") {
        return std::nullopt;
    }
    return kilobytes * 1024;
}

/// The count a line that begins with `field` states, the field's separator in it: a whole number to the
/// line's end, or nothing where no line begins with it or what follows is not one.
std::optional<std::uint64_t> countField(std::string_view text, std::string_view field) {
    const std::optional<std::string_view> line = lineAfter(text, field);
    if (!line.has_value()) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    const std::from_chars_result read = std::from_chars(line->data(), line->data() + line->size(), value);
    if (read.ec != std::errc{} || read.ptr != line->data() + line->size()) {
        return std::nullopt;
    }
    return value;
}
} // namespace

std::optional<float> hugePageShare(std::string_view rollup) {
    const auto kilobytes = [&](std::string_view field) -> std::optional<std::uint64_t> {
        std::optional<std::string_view> line = lineAfter(rollup, field);
        if (!line.has_value()) {
            return std::uint64_t{ 0 };
        }
        line->remove_prefix(std::min(line->find_first_not_of(' '), line->size()));
        std::uint64_t value = 0;
        const std::from_chars_result read = std::from_chars(line->data(), line->data() + line->size(), value);
        if (read.ec != std::errc{} || std::string_view(read.ptr, line->data() + line->size()) != " kB") {
            return std::nullopt;
        }
        return value;
    };

    const std::optional<std::uint64_t> anonymous = kilobytes("Anonymous:");
    const std::optional<std::uint64_t> transparent = kilobytes("AnonHugePages:");
    const std::optional<std::uint64_t> reserved = kilobytes("Private_Hugetlb:");
    if (!anonymous.has_value() || !transparent.has_value() || !reserved.has_value() || *anonymous + *reserved == 0) {
        return std::nullopt;
    }
    return static_cast<float>(
        static_cast<double>(*transparent + *reserved) / static_cast<double>(*anonymous + *reserved)
    );
}

std::optional<std::vector<std::uint32_t>> parseCpuList(std::string_view text) {
    constexpr std::uint32_t limit = 8192;
    const auto number = [](std::string_view digits, std::uint32_t& into) {
        const char* const end = digits.data() + digits.size();
        // The view is handed on with its size beside it.
        // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
        const std::from_chars_result read = std::from_chars(digits.data(), end, into);
        return !digits.empty() && read.ec == std::errc{} && read.ptr == end && into < limit;
    };

    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) {
        text.remove_suffix(1);
    }

    std::vector<std::uint32_t> cpus;
    while (true) {
        const std::size_t comma = text.find(',');
        const std::string_view range = text.substr(0, comma);
        const std::size_t dash = range.find('-');
        std::uint32_t first = 0;
        std::uint32_t last = 0;
        if (!number(range.substr(0, dash), first)) {
            return std::nullopt;
        }
        if (dash == std::string_view::npos) {
            last = first;
        } else if (!number(range.substr(dash + 1), last) || last < first) {
            return std::nullopt;
        }

        for (std::uint32_t cpu = first; cpu <= last; ++cpu) {
            cpus.push_back(cpu);
        }
        if (comma == std::string_view::npos) {
            return cpus;
        }
        text.remove_prefix(comma + 1);
    }
}

std::optional<std::uint64_t> compactionStalls(std::string_view vmstat) {
    return countField(vmstat, "compact_stall ");
}

std::optional<SwappedPages> swappedPages(std::string_view vmstat) {
    const std::optional<std::uint64_t> in = countField(vmstat, "pswpin ");
    const std::optional<std::uint64_t> out = countField(vmstat, "pswpout ");
    if (!in.has_value() || !out.has_value()) {
        return std::nullopt;
    }
    return SwappedPages{ .mIn = *in, .mOut = *out };
}

namespace {
/// The `total=` of the line `kind` starts: `some avg10=0.00 avg60=0.00 avg300=0.00 total=23007920`, its last word.
std::optional<std::chrono::microseconds> pressureTotal(const std::string_view pressure, const std::string_view kind) {
    constexpr std::string_view word = " total=";
    const std::optional<std::string_view> line = lineAfter(pressure, kind);
    const std::size_t at = line.has_value() ? line->rfind(word) : std::string_view::npos;
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view number = line->substr(at + word.size());
    std::int64_t microseconds = 0;
    const std::from_chars_result read = std::from_chars(number.data(), number.data() + number.size(), microseconds);
    if (read.ec != std::errc{} || read.ptr != number.data() + number.size() || microseconds < 0) {
        return std::nullopt;
    }
    return std::chrono::microseconds(microseconds);
}

/// `text` up to the line break the kernel ends an attribute with.
std::string_view wordOf(const std::string_view text) {
    return text.substr(0, text.find('\n'));
}
} // namespace

std::optional<std::chrono::microseconds> pressureSome(const std::string_view pressure) {
    return pressureTotal(pressure, "some");
}

std::optional<PressureStalls> pressureStalls(const std::string_view pressure) {
    const std::optional<std::chrono::microseconds> some = pressureTotal(pressure, "some");
    const std::optional<std::chrono::microseconds> full = pressureTotal(pressure, "full");
    if (!some.has_value() || !full.has_value()) {
        return std::nullopt;
    }
    return PressureStalls{ .mSome = *some, .mFull = *full };
}

std::optional<bool> onBattery(const std::span<const PowerSupply> supplies) {
    bool hasBattery = false;
    bool isFed = false;
    for (const PowerSupply& supply : supplies) {
        if (wordOf(supply.mScope) == "Device") {
            continue;
        }
        const bool isBattery = wordOf(supply.mType) == "Battery";
        hasBattery = hasBattery || isBattery;
        // `2` is a supply online at a voltage it can change.
        isFed = isFed || (!isBattery && !wordOf(supply.mOnline).empty() && wordOf(supply.mOnline) != "0");
    }
    return hasBattery ? std::optional(!isFed) : std::nullopt;
}

bool isHeldBack(const std::string_view profile) {
    const std::string_view name = wordOf(profile);
    return name == "low-power" || name == "cool" || name == "quiet";
}

IoCounts ioCounts(std::string_view io) {
    const std::optional<std::uint64_t> readBytes = countField(io, "rchar: ");
    const std::optional<std::uint64_t> writtenBytes = countField(io, "wchar: ");
    const std::optional<std::uint64_t> readCalls = countField(io, "syscr: ");
    const std::optional<std::uint64_t> writeCalls = countField(io, "syscw: ");
    const std::optional<std::uint64_t> storageRead = countField(io, "read_bytes: ");
    const std::optional<std::uint64_t> storageWritten = countField(io, "write_bytes: ");
    IoCounts counts;
    if (readBytes.has_value() && writtenBytes.has_value() && readCalls.has_value() && writeCalls.has_value()) {
        counts.mCalls = Process::Usage::Calls{ .mReadCalls = *readCalls,
            .mWriteCalls = *writeCalls,
            .mReadBytes = *readBytes,
            .mWrittenBytes = *writtenBytes };
    }
    if (storageRead.has_value() && storageWritten.has_value()) {
        counts.mStorage = Process::Usage::Storage{ .mReadBytes = *storageRead, .mWrittenBytes = *storageWritten };
    }
    return counts;
}

std::optional<DriverClient> driverClient(std::string_view fdinfo) {
    bool client = false;
    std::optional<std::uint64_t> id;
    Process::DriverMemory held;
    // Named, as MSVC reads a pointer to a member spelled inside a template's arguments as a qualified name.
    using Field = std::uint64_t Process::DriverMemory::*;
    const std::array<std::pair<std::string_view, Field>, 5> fields{ {
        { "drm-total-vram:", &Process::DriverMemory::mTotalVram },
        { "drm-resident-vram:", &Process::DriverMemory::mResidentVram },
        { "drm-total-gtt:", &Process::DriverMemory::mTotalGtt },
        { "drm-resident-gtt:", &Process::DriverMemory::mResidentGtt },
        { "drm-resident-cpu:", &Process::DriverMemory::mResidentCpu },
    } };
    const auto valueOf = [](std::string_view line, const std::string_view name) {
        line.remove_prefix(name.size());
        line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
        return line;
    };
    for (std::string_view rest = fdinfo; !rest.empty();) {
        const std::size_t end = rest.find('\n');
        const std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        client = client || line.starts_with("drm-driver:");
        if (constexpr std::string_view name = "drm-client-id:"; line.starts_with(name)) {
            const std::string_view value = valueOf(line, name);
            std::uint64_t number = 0;
            const std::from_chars_result read = std::from_chars(value.data(), value.data() + value.size(), number);
            if (read.ec != std::errc{} || read.ptr != value.data() + value.size()) {
                return std::nullopt;
            }
            id = number;
        }
        for (const auto& [name, field] : fields) {
            if (!line.starts_with(name)) {
                continue;
            }
            const std::string_view value = valueOf(line, name);
            std::uint64_t size = 0;
            const std::from_chars_result read = std::from_chars(value.data(), value.data() + value.size(), size);
            const std::string_view unit(read.ptr, value.data() + value.size());
            if (read.ec != std::errc{}) {
                return std::nullopt;
            }
            if (unit == " KiB") {
                size *= 1024;
            } else if (unit == " MiB") {
                size *= 1024 * 1024;
            } else if (!unit.empty()) {
                return std::nullopt;
            }
            held.*field = size;
        }
    }
    if (!client || !id.has_value()) {
        return std::nullopt;
    }
    return DriverClient{ .mId = *id, .mMemory = held };
}

std::optional<std::uint64_t> availableMemory(std::string_view meminfo) {
    return kilobytesField(meminfo, "MemAvailable:");
}

std::optional<std::uint64_t> fileCache(std::string_view meminfo) {
    const std::optional<std::uint64_t> active = kilobytesField(meminfo, "Active(file):");
    const std::optional<std::uint64_t> inactive = kilobytesField(meminfo, "Inactive(file):");
    if (!active.has_value() || !inactive.has_value()) {
        return std::nullopt;
    }
    return *active + *inactive;
}

std::uint64_t lessSwap(const std::uint64_t room, std::string_view status) {
    return room - std::min(room, kilobytesField(status, "VmSwap:").value_or(0));
}

std::optional<Process::MemoryHeld> memoryHeld(std::string_view status) {
    const std::optional<std::uint64_t> anonymous = kilobytesField(status, "RssAnon:");
    const std::optional<std::uint64_t> swapped = kilobytesField(status, "VmSwap:");
    const std::optional<std::uint64_t> resident = kilobytesField(status, "VmRSS:");
    const std::optional<std::uint64_t> most = kilobytesField(status, "VmHWM:");
    if (!anonymous.has_value() || !swapped.has_value() || !resident.has_value() || !most.has_value()) {
        return std::nullopt;
    }
    return Process::MemoryHeld{ .mAnonymousResident = *anonymous,
        .mAnonymousElsewhere = *swapped,
        .mElsewhereIs = Process::MemoryHeld::Elsewhere::SwappedOut,
        .mResident = *resident,
        .mResidentMost = *most };
}

std::optional<std::string_view> unifiedCgroup(std::string_view cgroup) {
    constexpr std::string_view prefix = "0::";
    for (std::string_view rest = cgroup; !rest.empty();) {
        const std::size_t end = rest.find('\n');
        const std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        if (line.starts_with(prefix) && line.size() > prefix.size() && line[prefix.size()] == '/') {
            return line.substr(prefix.size());
        }
    }
    return std::nullopt;
}

std::optional<std::string_view> cgroupParent(const std::string_view group) {
    const std::size_t slash = group.find_last_of('/');
    if (group.size() <= 1 || slash == std::string_view::npos) {
        return std::nullopt;
    }
    return slash == 0 ? group.substr(0, 1) : group.substr(0, slash);
}

std::optional<std::uint64_t> cgroupBytes(std::string_view text) {
    while (!text.empty() && text.back() == '\n') {
        text.remove_suffix(1);
    }
    std::uint64_t bytes = 0;
    const std::from_chars_result read = std::from_chars(text.data(), text.data() + text.size(), bytes);
    if (text.empty() || read.ec != std::errc{} || read.ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return bytes;
}

std::uint64_t cgroupFileBytes(std::string_view stat) {
    std::uint64_t bytes = 0;
    for (std::string_view rest = stat; !rest.empty();) {
        const std::size_t end = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        for (const std::string_view field : { std::string_view("inactive_file "), std::string_view("active_file ") }) {
            if (!line.starts_with(field)) {
                continue;
            }
            line.remove_prefix(field.size());
            std::uint64_t value = 0;
            const std::from_chars_result read = std::from_chars(line.data(), line.data() + line.size(), value);
            if (!line.empty() && read.ec == std::errc{} && read.ptr == line.data() + line.size()) {
                bytes += value;
            }
            break;
        }
    }
    return bytes;
}

std::optional<ProcessStat> processStat(std::string_view stat) noexcept {
    const std::size_t named = stat.rfind(')');
    if (named == std::string_view::npos) {
        return std::nullopt;
    }

    // The fields past the name, each after one space: the state is the third of the line, so the twentieth is
    // the eighteenth after it.
    std::array<std::string_view, 20> fields{};
    std::string_view rest = stat.substr(named + 1);
    for (std::string_view& field : fields) {
        if (!rest.starts_with(' ')) {
            return std::nullopt;
        }
        rest.remove_prefix(1);
        const std::size_t ends = std::min(rest.find_first_of(" \n"), rest.size());
        field = rest.substr(0, ends);
        rest.remove_prefix(ends);
    }

    const auto number = [](std::string_view text, auto& into) {
        const std::from_chars_result read = std::from_chars(text.data(), text.data() + text.size(), into);
        return !text.empty() && read.ec == std::errc{} && read.ptr == text.data() + text.size();
    };
    ProcessStat stated;
    if (fields[0].size() != 1 || !number(fields[1], stated.mParent) || !number(fields[17], stated.mThreads)
        || !number(fields[19], stated.mStartTicks)) {
        return std::nullopt;
    }
    stated.mState = fields[0][0];
    return stated;
}

std::optional<std::uint32_t> tracerPid(std::string_view status) {
    const std::optional<std::uint64_t> stated = countField(status, "TracerPid:\t");
    if (!stated.has_value() || !std::in_range<std::uint32_t>(*stated)) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(*stated);
}

std::optional<std::uint16_t> pciId(std::string_view text) {
    if (text.ends_with('\n')) {
        text.remove_suffix(1);
    }
    if (text.size() != 6 || !text.starts_with("0x")) {
        return std::nullopt;
    }
    text.remove_prefix(2);
    std::uint16_t id = 0;
    const std::from_chars_result read = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    if (read.ec != std::errc{} || read.ptr != text.data() + text.size()) {
        return std::nullopt;
    }
    return id;
}
} // namespace Platform::LinuxText
