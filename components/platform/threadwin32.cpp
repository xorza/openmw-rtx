#include "thread.hpp"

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

struct Times {
    /// In Windows' own ticks.
    std::uint64_t mMade;
    std::chrono::nanoseconds mRan;
};

Times timesOf(const HANDLE thread) {
    // Each time in 100-nanosecond ticks, the kernel's and the user's apart.
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    GetThreadTimes(thread, &created, &exited, &kernel, &user);
    const auto ticks
        = [](const FILETIME& time) { return std::uint64_t{ time.dwHighDateTime } << 32 | time.dwLowDateTime; };
    return { .mMade = ticks(created),
        .mRan = std::chrono::nanoseconds(static_cast<std::int64_t>((ticks(kernel) + ticks(user)) * 100)) };
}

/// **By the thread's cycles, as its times move in ticks of 15.6 ms**, longer than a frame. Windows counts them by the
/// processor's time stamp, whose rate it does not say, so that is measured against the wall's clock since this was
/// made.
class WindowsThreadClock final : public Common::ThreadClock {
public:
    WindowsThreadClock()
        : mMadeAt(std::chrono::steady_clock::now())
        , mMadeStamp(__rdtsc())
        , mCycles(cyclesOfThisThread()) {}

    Common::ThreadMoment read() override {
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        const std::uint64_t stamps = __rdtsc() - mMadeStamp;
        const std::uint64_t cycles = cyclesOfThisThread();
        if (stamps > 0) {
            // What was added since the last reading alone, so a better rate moves nothing already counted.
            const double perStamp
                = std::chrono::duration<double, std::nano>(now - mMadeAt).count() / static_cast<double>(stamps);
            mRan += std::chrono::nanoseconds(
                static_cast<std::int64_t>(static_cast<double>(cycles - mCycles) * perStamp)
            );
            mCycles = cycles;
        }
        return { .mAt = now, .mRan = mRan };
    }

private:
    static std::uint64_t cyclesOfThisThread() {
        ULONG64 cycles = 0;
        QueryThreadCycleTime(GetCurrentThread(), &cycles);
        return cycles;
    }

    std::chrono::steady_clock::time_point mMadeAt;
    std::uint64_t mMadeStamp;
    std::uint64_t mCycles;
    std::chrono::nanoseconds mRan{};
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
    return timesOf(GetCurrentThread()).mRan;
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
        const Times times = timesOf(thread);
        if (times.mMade < firstMade) {
            firstMade = times.mMade;
            first = threads.size();
        }
        threads.push_back({ .mName = nameOf(thread), .mRan = times.mRan });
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
