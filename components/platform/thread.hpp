#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <components/common/vitals/threadclock.hpp>

/// What each system names and measures of a thread, and how every thread here starts: a
/// `std::jthread`, named, under the terminate handler of the thread that made it.
namespace Platform {
/// How much of a thread's name every system keeps: Linux's limit, applied everywhere, so a thread
/// reads the same in a report from any system.
inline constexpr std::size_t sThreadNameLength = 15;

/// Names the calling thread `name`, as a debugger, a profiler and a crash report show it, cut to
/// `sThreadNameLength`.
void nameThisThread(std::string_view name);

/// The calling thread's name, as `nameThisThread` left it, or empty where it has none.
std::string nameOfThisThread();

/// How long the calling thread ran on a CPU since it started, in its own code and in the system's for
/// it: what a pool of workers is busy for, which a wall clock cannot tell from a wait.
std::chrono::nanoseconds cpuTimeOfThisThread();

/// What the calling thread has come to (`Common::ThreadMoment`), for it alone to ask again and again. Linux says how
/// long it stood ready where the kernel keeps its scheduler's statistics, and Windows neither that nor the pages
/// fetched.
std::unique_ptr<Common::ThreadClock> clockOfThisThread();

struct ThreadUse {
    /// The one that the process began with.
    bool mIsFirst = false;

    /// As `nameOfThisThread` says it.
    std::string mName;
    std::chrono::nanoseconds mRan{};
    std::optional<std::chrono::nanoseconds> mReady = std::nullopt;
};

/// Every thread of the process, a library's too.
std::vector<ThreadUse> threadsOfThisProcess();

/// Sleeps `period`, or until a stop is asked of `stop`, and says whether it slept the whole of it:
/// a periodic thread's wait, which a stop ends at once rather than a period later. A token with no
/// stop state sleeps the period out.
bool sleepUnlessStopped(const std::stop_token& stop, std::chrono::nanoseconds period);

/// Lowers the calling thread to run only where nothing else wants a CPU: Linux's idle policy, Windows' lowest
/// priority in background mode, which lowers its I/O as well. The system's error where it refused, else none.
std::error_code lowerThisThreadToIdle();

/// A thread running `work`, handed its `std::stop_token` where it takes one.
///
/// **Every thread starts named, and under the terminate handler of the thread that made it.** MSVC keeps
/// that handler per thread and starts each new one on the default, which aborts and says nothing;
/// elsewhere setting it changes nothing. A test's death handler needs the copy; the crash catcher sets
/// its own on every thread the loader starts.
template <class Work>
std::jthread startThread(std::string_view name, Work work) {
    return std::jthread([name = std::string(name), onTerminate = std::get_terminate(),
                            work = std::move(work)](const std::stop_token& stop) mutable {
        std::set_terminate(onTerminate);
        nameThisThread(name);
        if constexpr (std::is_invocable_v<Work&, std::stop_token>) {
            work(std::move(stop));
        } else {
            work();
        }
    });
}
} // namespace Platform
