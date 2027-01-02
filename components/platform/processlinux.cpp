#include "process.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <sched.h>
// NOLINTNEXTLINE(modernize-deprecated-headers): POSIX's `kill`, which <csignal> need not declare
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <components/common/language/result.hpp>

#include "folder.hpp"
#include "kernelfilelinux.hpp"
#include "linuxtext.hpp"

namespace Platform::Process {
bool setEnvironmentDefault(const char* name, const char* value) {
    if (std::getenv(name) != nullptr) {
        return false;
    }

    setenv(name, value, 0); // NOLINT(concurrency-mt-unsafe): before any thread starts, as the header says
    return true;
}

void setEnvironment(const char* name, const char* value) {
    setenv(name, value, 1); // NOLINT(concurrency-mt-unsafe): before any thread starts, as the header says
}

void setEnvironmentPath(const char* name, const std::filesystem::path& value) {
    setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe): before any thread starts, as the header says
}

std::optional<std::filesystem::path> environmentPath(const char* name) {
    const char* const value = std::getenv(name);
    if (value == nullptr) {
        return std::nullopt;
    }
    return std::filesystem::path(value);
}

std::optional<std::filesystem::path> executable() {
    std::error_code error;
    std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) {
        return std::nullopt;
    }
    return path;
}

std::vector<std::string> commandLine(const std::int32_t argc, char** const argv) {
    return std::vector<std::string>(argv, argv + argc);
}

void attachParentConsole() {}

bool standardErrorTakesColour() {
    return std::getenv("TERM") != nullptr && isatty(STDERR_FILENO) != 0;
}

std::string_view executableSuffix() {
    return "";
}

std::uint32_t currentId() {
    return static_cast<std::uint32_t>(getpid());
}

bool isRunning(const std::uint32_t id) {
    if (id == 0 || id > static_cast<std::uint32_t>(std::numeric_limits<pid_t>::max())) {
        return false;
    }

    // Signal nought checks and sends nothing; a process of another user answers "not permitted",
    // which is an answer about a process that exists.
    return kill(static_cast<pid_t>(id), 0) == 0 || errno == EPERM;
}

std::uint64_t currentThreadId() {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): Linux's syscall
    return static_cast<std::uint64_t>(syscall(SYS_gettid));
}

void restartOnHugePages(char** argv) {
    if (!setEnvironmentDefault("GLIBC_TUNABLES", "glibc.malloc.hugetlb=1")) {
        return;
    }

    // Returns only where the system would not start it, and the run goes on as it was, with
    // the environment as it was: a tunable glibc read none of is not one to hand on.
    if (const std::optional<std::filesystem::path> self = executable()) {
        execv(self->c_str(), argv);
    }
    unsetenv("GLIBC_TUNABLES"); // NOLINT(concurrency-mt-unsafe): the process's first act, before any thread
}

bool refuseTransparentHugePages() {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): Linux's prctl
    return prctl(PR_SET_THP_DISABLE, 1, 0, 0, 0) == 0;
}

std::optional<DesktopSession> desktopSession() {
    return std::nullopt;
}

std::optional<float> hugePageShare() {
    // The rollup is some twenty short lines.
    std::array<char, 4096> buffer{};
    const std::optional<std::string_view> rollup = KernelFile::read("/proc/self/smaps_rollup", buffer);
    if (!rollup.has_value()) {
        return std::nullopt;
    }
    return LinuxText::hugePageShare(*rollup);
}

std::optional<std::uint64_t> compactionStalls() {
    // The counters are some hundred and fifty short lines.
    std::array<char, 16384> buffer{};
    const std::optional<std::string_view> vmstat = KernelFile::read("/proc/vmstat", buffer);
    if (!vmstat.has_value()) {
        return std::nullopt;
    }
    return LinuxText::compactionStalls(*vmstat);
}

std::optional<MemoryHeld> memoryHeld() {
    // The status is some sixty short lines.
    std::array<char, 8192> buffer{};
    const std::optional<std::string_view> status = KernelFile::read("/proc/self/status", buffer);
    if (!status.has_value()) {
        return std::nullopt;
    }
    return LinuxText::memoryHeld(*status);
}

std::optional<PrivateMemoryHeld> privateMemoryHeld() {
    return std::nullopt;
}

std::optional<DriverMemory> driverMemory() {
    // Every open file's information, the DRM clients among them: one for the device, and any a library opened.
    // **Each client once**: a file duplicated or shared states its client again, and the handheld's Vulkan
    // device is two files of one client, which read the process's memory twice.
    std::optional<DriverMemory> summed;
    std::vector<std::uint64_t> counted;
    const Result<std::vector<std::filesystem::directory_entry>, std::error_code> files
        = listFolder("/proc/self/fdinfo");
    if (!files.isOk()) {
        return std::nullopt;
    }
    std::array<char, 8192> buffer{};
    for (const std::filesystem::directory_entry& entry : files.value()) {
        const std::optional<std::string_view> text = KernelFile::read(entry.path().c_str(), buffer);
        if (!text.has_value()) {
            continue;
        }
        const std::optional<LinuxText::DriverClient> client = LinuxText::driverClient(*text);
        if (!client.has_value() || std::ranges::find(counted, client->mId) != counted.end()) {
            continue;
        }
        counted.push_back(client->mId);
        if (!summed.has_value()) {
            summed.emplace();
        }
        DriverMemory& into = *summed;
        const DriverMemory& held = client->mMemory;
        into.mTotalVram += held.mTotalVram;
        into.mResidentVram += held.mResidentVram;
        into.mTotalGtt += held.mTotalGtt;
        into.mResidentGtt += held.mResidentGtt;
        into.mResidentCpu += held.mResidentCpu;
    }
    return summed;
}

namespace {
/// The logical CPUs of the performance cores, or none where the system has one core type or does not say which is
/// which.
std::vector<std::uint32_t> performanceCpus() {
    // The kernel lists each core type apart only on a hybrid part, which is the one case there is
    // a choice to make. Sysfs writes less than a page, and 64 KiB is the largest page x86-64 and
    // arm64 have.
    std::array<char, 65536> buffer{};
    const std::optional<std::string_view> text = KernelFile::read("/sys/devices/cpu_core/cpus", buffer);
    if (!text.has_value()) {
        return {};
    }
    return LinuxText::parseCpuList(*text).value_or(std::vector<std::uint32_t>{});
}

/// Keeps every thread there is, and so each that one of them starts, on `cpus`, or answers false.
bool keepThreadsTo(const std::span<const std::uint32_t> cpus) {
    cpu_set_t set;
    CPU_ZERO(&set);
    for (const std::uint32_t cpu : cpus) {
        if (cpu >= CPU_SETSIZE) {
            return false;
        }
        CPU_SET(cpu, &set);
    }

    // **Every thread, and again until a pass finds none new**: the mask is a thread's own, and a
    // thread started while the first pass ran took its maker's mask from before.
    std::set<pid_t> kept;
    for (bool found = true; found;) {
        found = false;
        const Result<std::vector<std::filesystem::directory_entry>, std::error_code> threads
            = listFolder("/proc/self/task");
        if (!threads.isOk()) {
            return false;
        }
        for (const std::filesystem::directory_entry& entry : threads.value()) {
            pid_t thread = 0;
            const std::string name = entry.path().filename().native();
            if (std::from_chars(name.data(), name.data() + name.size(), thread).ec != std::errc{}
                || !kept.insert(thread).second) {
                continue;
            }
            found = true;
            // A thread that ended since the listing is not an error.
            if (sched_setaffinity(thread, sizeof(set), &set) != 0 && errno != ESRCH) {
                return false;
            }
        }
    }
    return true;
}
} // namespace

std::size_t keepToPerformanceCores() {
    const std::vector<std::uint32_t> cpus = performanceCpus();
    return !cpus.empty() && keepThreadsTo(cpus) ? cpus.size() : 0;
}

std::size_t keepToCpus(const std::size_t count) {
    assert(count > 0);
    cpu_set_t usable;
    CPU_ZERO(&usable);
    if (sched_getaffinity(0, sizeof(usable), &usable) != 0) {
        return 0;
    }
    std::vector<std::uint32_t> cpus = performanceCpus();
    std::erase_if(cpus, [&](const std::uint32_t cpu) { return !CPU_ISSET(cpu, &usable); });
    for (const std::uint32_t fast : cpus) {
        CPU_CLR(fast, &usable);
    }
    for (std::uint32_t cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (CPU_ISSET(cpu, &usable)) {
            cpus.push_back(cpu);
        }
    }
    cpus.resize(std::min(count, cpus.size()));
    return keepThreadsTo(cpus) ? cpus.size() : 0;
}

std::size_t usableCpuCount() {
    // A mask past `CPU_SETSIZE`, a machine of more than 1024 CPUs, is refused, and every CPU counts.
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        return std::max<std::size_t>(1, static_cast<std::size_t>(CPU_COUNT(&set)));
    }
    return std::max<std::size_t>(1, std::thread::hardware_concurrency());
}

bool startedFromTerminal() {
    return isatty(STDIN_FILENO) != 0;
}

bool showsADesktop() {
    return true;
}

std::string shellWord(std::string_view text) {
    std::string word = "'";
    for (const char c : text) {
        word += c == '\'' ? std::string("'\\''") : std::string(1, c);
    }
    return word + "'";
}

CommandEnd runShell(const std::string& line) {
    // Runs the command line its caller built.
    // NOLINTNEXTLINE(bugprone-command-processor)
    const std::int32_t status = std::system(line.c_str());

    // No shell at all: what a shell answers for a command it could not run.
    if (status == -1) {
        return CommandEnd{ .mExitCode = 127 };
    }
    if (WIFSIGNALED(status)) {
        return CommandEnd{ .mSignal = WTERMSIG(status) };
    }
    return CommandEnd{ .mExitCode = static_cast<std::uint32_t>(WEXITSTATUS(status)) };
}

std::optional<Usage> usage() {
    // The times, the faults and the switches by the call that sums every thread, those that ended among them;
    // the calls' traffic and the storage's by the task's I/O accounting; the start by the process's own stat,
    // on the clock that counts a suspend, as the kernel stamps a start.
    rusage spent{};
    if (getrusage(RUSAGE_SELF, &spent) != 0) {
        return std::nullopt;
    }

    // Each is some ten short fields, and the second is parsed before the buffer is read into again.
    std::array<char, 2048> buffer{};
    const std::optional<std::string_view> ioText = KernelFile::read("/proc/self/io", buffer);
    const LinuxText::IoCounts io = ioText.has_value() ? LinuxText::ioCounts(*ioText) : LinuxText::IoCounts{};
    const std::optional<std::string_view> statText = KernelFile::read("/proc/self/stat", buffer);
    const std::optional<LinuxText::ProcessStat> stat
        = statText.has_value() ? LinuxText::processStat(*statText) : std::nullopt;
    // NOLINTNEXTLINE(google-runtime-int): sysconf's type
    const long ticksASecond = sysconf(_SC_CLK_TCK);
    timespec now{};
    if (!stat.has_value() || ticksASecond <= 0 || clock_gettime(CLOCK_BOOTTIME, &now) != 0) {
        return std::nullopt;
    }

    const auto spanOf = [](const timeval& time) {
        return std::chrono::nanoseconds(std::chrono::seconds(time.tv_sec) + std::chrono::microseconds(time.tv_usec));
    };
    const std::chrono::nanoseconds sinceBoot = std::chrono::seconds(now.tv_sec) + std::chrono::nanoseconds(now.tv_nsec);
    const auto ticks = static_cast<std::uint64_t>(ticksASecond);
    const std::chrono::nanoseconds started = std::chrono::seconds(static_cast<std::int64_t>(stat->mStartTicks / ticks))
        + std::chrono::nanoseconds(static_cast<std::int64_t>(stat->mStartTicks % ticks * 1'000'000'000 / ticks));
    return Usage{
        .mLived = sinceBoot - started,
        .mUser = spanOf(spent.ru_utime),
        .mSystem = spanOf(spent.ru_stime),
        .mFaults = static_cast<std::uint64_t>(spent.ru_minflt) + static_cast<std::uint64_t>(spent.ru_majflt),
        .mCalls = io.mCalls,
        .mMajorFaults = static_cast<std::uint64_t>(spent.ru_majflt),
        .mStorage = io.mStorage,
        .mSwitches = Usage::Switches{ .mVoluntary = static_cast<std::uint64_t>(spent.ru_nvcsw),
            .mInvoluntary = static_cast<std::uint64_t>(spent.ru_nivcsw) },
    };
}

std::optional<MachineStalls> machineStalls() {
    // The pressure files are two lines each; the counters some hundred and fifty short ones. Each is parsed
    // before the buffer is read into again.
    std::array<char, 16384> buffer{};
    const auto pressure = [&](const char* const path) -> std::optional<LinuxText::PressureStalls> {
        const std::optional<std::string_view> text = KernelFile::read(path, buffer);
        return text.has_value() ? LinuxText::pressureStalls(*text) : std::nullopt;
    };
    const std::optional<LinuxText::PressureStalls> memory = pressure("/proc/pressure/memory");
    const std::optional<LinuxText::PressureStalls> storage = pressure("/proc/pressure/io");
    const std::optional<std::string_view> cpu = KernelFile::read("/proc/pressure/cpu", buffer);
    const std::optional<std::chrono::microseconds> cpuSome
        = cpu.has_value() ? LinuxText::pressureSome(*cpu) : std::nullopt;
    const std::optional<std::string_view> vmstat = KernelFile::read("/proc/vmstat", buffer);
    const std::optional<LinuxText::SwappedPages> swapped
        = vmstat.has_value() ? LinuxText::swappedPages(*vmstat) : std::nullopt;
    // NOLINTNEXTLINE(google-runtime-int): sysconf's type
    const long pageBytes = sysconf(_SC_PAGESIZE);
    if (!memory.has_value() || !storage.has_value() || !cpuSome.has_value() || !swapped.has_value() || pageBytes <= 0) {
        return std::nullopt;
    }

    return MachineStalls{
        .mMemorySome = memory->mSome,
        .mMemoryFull = memory->mFull,
        .mStorageSome = storage->mSome,
        .mStorageFull = storage->mFull,
        .mCpuSome = *cpuSome,
        .mSwappedInBytes = swapped->mIn * static_cast<std::uint64_t>(pageBytes),
        .mSwappedOutBytes = swapped->mOut * static_cast<std::uint64_t>(pageBytes),
    };
}
} // namespace Platform::Process
