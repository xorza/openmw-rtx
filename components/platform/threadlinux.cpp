#include "thread.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <unistd.h>

#include <components/common/vitals/threadclock.hpp>

namespace Platform {
namespace {
class LinuxThreadClock final : public Common::ThreadClock {
public:
    // "/proc/thread-self" is the thread that opens it, whoever reads it after.
    LinuxThreadClock()
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): Linux's open
        : mSchedule(open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC)) {}

    ~LinuxThreadClock() override {
        if (mSchedule >= 0) {
            close(mSchedule);
        }
    }

    Common::ThreadMoment read() override {
        Common::ThreadMoment now{
            .mAt = std::chrono::steady_clock::now(), .mRan = cpuTimeOfThisThread(), .mReady = readReady()
        };
        rusage used{};
        if (getrusage(RUSAGE_THREAD, &used) == 0) {
            now.mPagesFetched = static_cast<std::uint64_t>(used.ru_majflt);
        }
        return now;
    }

private:
    /// The second of three numbers: nanoseconds run, nanoseconds ready, and times it was let run.
    std::optional<std::chrono::nanoseconds> readReady() const {
        std::array<char, 96> text{};
        const ssize_t length = mSchedule < 0 ? -1 : pread(mSchedule, text.data(), text.size(), 0);
        if (length <= 0) {
            return std::nullopt;
        }
        const char* const end = text.data() + length;
        const char* const first = std::find(text.cbegin(), text.cbegin() + length, ' ');
        std::int64_t ready = 0;
        if (first == end || std::from_chars(first + 1, end, ready).ec != std::errc()) {
            return std::nullopt;
        }
        return std::chrono::nanoseconds(ready);
    }

    std::int32_t mSchedule;
};
} // namespace

void nameThisThread(const std::string_view name) {
    // Linux refuses a name of sixteen bytes or more, terminator included, rather than cutting it.
    const std::string kept(name.substr(0, sThreadNameLength));
    pthread_setname_np(pthread_self(), kept.c_str());
}

std::string nameOfThisThread() {
    char name[64] = {};
    pthread_getname_np(pthread_self(), name, sizeof(name));
    return name;
}

std::chrono::nanoseconds cpuTimeOfThisThread() {
    timespec spent{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &spent);
    return std::chrono::seconds(spent.tv_sec) + std::chrono::nanoseconds(spent.tv_nsec);
}

std::unique_ptr<Common::ThreadClock> clockOfThisThread() {
    return std::make_unique<LinuxThreadClock>();
}

std::error_code lowerThisThreadToIdle() {
    sched_param param{};
    param.sched_priority = 0;
    return std::error_code(pthread_setschedparam(pthread_self(), SCHED_IDLE, &param), std::generic_category());
}
} // namespace Platform
