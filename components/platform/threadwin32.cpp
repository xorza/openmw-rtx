#include "thread.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <ratio>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <intrin.h>

#include <components/common/vitals/threadclock.hpp>

#include "windows.hpp"

// After what it needs from Windows.h.
#include <TlHelp32.h>

namespace Platform {
namespace {
std::string nameOf(const HANDLE thread) {
    PWSTR wide = nullptr;
    if (FAILED(GetThreadDescription(thread, &wide))) {
        return {};
    }

    const std::int32_t length = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    std::string name(static_cast<std::size_t>(length > 0 ? length - 1 : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, name.data(), length, nullptr, nullptr);
    LocalFree(wide);
    return name;
}

/// When `thread` was made, in Windows' own ticks.
std::uint64_t madeAt(const HANDLE thread) {
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    GetThreadTimes(thread, &created, &exited, &kernel, &user);
    return std::uint64_t{ created.dwHighDateTime } << 32 | created.dwLowDateTime;
}

/// How long a step of the processor's time stamp is, held against the wall's clock for a millisecond, which is right to
/// a few parts in ten thousand: Windows counts a thread's cycles by the stamp, and does not say its rate. The middle of
/// three, as the system may take the processor between a reading of the one clock and of the other.
double measureStamp() {
    std::array<double, 3> rates{};
    for (double& rate : rates) {
        const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
        const std::uint64_t first = __rdtsc();
        std::chrono::steady_clock::time_point now = began;
        while (now - began < std::chrono::milliseconds(1)) {
            now = std::chrono::steady_clock::now();
        }
        rate = std::chrono::duration<double, std::nano>(now - began).count() / static_cast<double>(__rdtsc() - first);
    }
    std::ranges::sort(rates);
    return rates[1];
}

/// How long `thread` ran, **by its cycles, as its times move in ticks of 15.6 ms**, longer than a frame and than many a
/// thread lives.
std::chrono::nanoseconds ranOf(const HANDLE thread) {
    static const double sNanosecondsAStamp = measureStamp();
    ULONG64 cycles = 0;
    QueryThreadCycleTime(thread, &cycles);
    return std::chrono::nanoseconds(static_cast<std::int64_t>(static_cast<double>(cycles) * sNanosecondsAStamp));
}

class WindowsThreadClock final : public Common::ThreadClock {
public:
    Common::ThreadMoment read() override {
        return { .mAt = std::chrono::steady_clock::now(), .mRan = ranOf(GetCurrentThread()) };
    }
};
} // namespace

void nameThisThread(std::string_view name) {
    name = name.substr(0, sThreadNameLength);
    const std::int32_t length
        = MultiByteToWideChar(CP_UTF8, 0, name.data(), static_cast<std::int32_t>(name.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, name.data(), static_cast<std::int32_t>(name.size()), wide.data(), length);
    SetThreadDescription(GetCurrentThread(), wide.c_str());
}

std::string nameOfThisThread() {
    return nameOf(GetCurrentThread());
}

std::chrono::nanoseconds cpuTimeOfThisThread() {
    return ranOf(GetCurrentThread());
}

std::unique_ptr<Common::ThreadClock> clockOfThisThread() {
    return std::make_unique<WindowsThreadClock>();
}

std::vector<ThreadUse> threadsOfThisProcess() {
    std::vector<ThreadUse> threads;
    const HANDLE listed = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (listed == INVALID_HANDLE_VALUE) {
        return threads;
    }
    std::uint64_t firstMade = std::numeric_limits<std::uint64_t>::max();
    std::size_t first = 0;
    const DWORD process = GetCurrentProcessId();
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL found = Thread32First(listed, &entry); found; found = Thread32Next(listed, &entry)) {
        if (entry.th32OwnerProcessID != process) {
            continue;
        }
        const HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID);
        if (thread == nullptr) {
            continue;
        }
        if (const std::uint64_t made = madeAt(thread); made < firstMade) {
            firstMade = made;
            first = threads.size();
        }
        threads.push_back({ .mName = nameOf(thread), .mRan = ranOf(thread) });
        CloseHandle(thread);
    }
    CloseHandle(listed);
    if (!threads.empty()) {
        threads[first].mIsFirst = true;
    }
    return threads;
}

std::error_code lowerThisThreadToIdle() {
    if (SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST)
        && SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN)) {
        return {};
    }
    return std::error_code(static_cast<std::int32_t>(GetLastError()), std::system_category());
}
} // namespace Platform
