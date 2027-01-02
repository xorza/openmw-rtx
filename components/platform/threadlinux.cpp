#include "thread.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <unistd.h>

#include <components/common/language/result.hpp>
#include <components/common/text/conversion.hpp>
#include <components/common/vitals/threadclock.hpp>

#include "folder.hpp"
#include "kernelfilelinux.hpp"

namespace Platform {
namespace {
struct Scheduled {
    std::chrono::nanoseconds mRan;
    std::chrono::nanoseconds mReady;
};

/// A thread's `schedstat`: nanoseconds run, nanoseconds ready, and how often it was let run.
std::optional<Scheduled> readScheduled(const std::string_view text) {
    const std::size_t between = text.find(' ');
    if (between == std::string_view::npos) {
        return std::nullopt;
    }
    const std::optional<std::int64_t> ran = Common::toNumeric<std::int64_t>(text.substr(0, between));
    const std::optional<std::int64_t> ready = Common::toNumeric<std::int64_t>(text.substr(between + 1));
    if (!ran.has_value() || !ready.has_value()) {
        return std::nullopt;
    }
    return Scheduled{ .mRan = std::chrono::nanoseconds(*ran), .mReady = std::chrono::nanoseconds(*ready) };
}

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
    std::optional<std::chrono::nanoseconds> readReady() const {
        std::array<char, 96> text{};
        const ssize_t length = mSchedule < 0 ? -1 : pread(mSchedule, text.data(), text.size(), 0);
        if (length <= 0) {
            return std::nullopt;
        }
        const std::optional<Scheduled> scheduled
            = readScheduled(std::string_view(text.data(), static_cast<std::size_t>(length)));
        return scheduled.has_value() ? std::optional(scheduled->mReady) : std::nullopt;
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

std::vector<ThreadUse> threadsOfThisProcess() {
    std::vector<ThreadUse> threads;
    const Result<std::vector<std::filesystem::directory_entry>, std::error_code> listed = listFolder("/proc/self/task");
    if (!listed.isOk()) {
        return threads;
    }
    const std::string first = std::to_string(getpid());
    std::array<char, 128> buffer{};
    for (const std::filesystem::directory_entry& entry : listed.value()) {
        // One that ended since the listing is none.
        const std::optional<std::string_view> name = KernelFile::read((entry.path() / "comm").c_str(), buffer);
        if (!name.has_value()) {
            continue;
        }
        ThreadUse thread{ .mIsFirst = entry.path().filename() == first,
            .mName = std::string(name->substr(0, name->find('\n'))) };
        const std::optional<std::string_view> spent = KernelFile::read((entry.path() / "schedstat").c_str(), buffer);
        if (const std::optional<Scheduled> scheduled = spent.has_value() ? readScheduled(*spent) : std::nullopt) {
            thread.mRan = scheduled->mRan;
            thread.mReady = scheduled->mReady;
        }
        threads.push_back(std::move(thread));
    }
    return threads;
}

std::error_code lowerThisThreadToIdle() {
    sched_param param{};
    param.sched_priority = 0;
    return std::error_code(pthread_setschedparam(pthread_self(), SCHED_IDLE, &param), std::generic_category());
}
} // namespace Platform
