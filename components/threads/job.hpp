#pragma once

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <exception>
#include <future>
#include <stop_token>
#include <utility>

#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadvitals.hpp>

#include "jobprogress.hpp"
#include "threadsystem.hpp"

namespace Threads {
/// One task on a thread of its own: started once, counted as it goes, its end and what it threw
/// waited for from any thread, and asked to stop when this goes — the work hears it through the
/// token it is handed, and should give up at the next step rather than finish. Declare it last
/// in whatever owns it, so it is joined before the members its work reads go.
class Job {
public:
    Job() = default;

    /// Stops the work and joins it.
    ~Job() = default;

    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;

    /// Runs `work(stop, job)` on a thread named `name`, where `work` calls `job.advance()` for
    /// each of the `count` steps it makes. Once, and of one step at least: a job of none could
    /// not say it is unfinished.
    template <class Work>
    void start(ThreadSystem& threads, const Common::Label name, const std::uint32_t count, Work work) {
        assert(count > 0 && "a job of no steps");
        assert(!mThread.isStarted() && "a job started twice");
        mCount = count;
        mName = name;
        std::promise<void> promise;
        mDone = promise.get_future().share();
        mThread = threads.start(
            name, Priority::Normal,
            [this, work = std::move(work), promise = std::move(promise)](const std::stop_token& stop) mutable {
                // Nothing after the work inside the `try`: for work that always throws, MSVC
                // calls whatever follows it unreachable, and the build treats that as an error.
                std::exception_ptr failed;
                try {
                    work(stop, *this);
                } catch (...) {
                    failed = std::current_exception();
                }

                if (failed != nullptr) {
                    promise.set_exception(failed);
                } else {
                    promise.set_value();
                }
            }
        );
    }

    /// One more step made. From any thread the work runs on.
    void advance() { mMade.fetch_add(1, std::memory_order_relaxed); }

    /// Blocks until the work has returned, and throws what it threw. Every call after the first
    /// answers at once; each is a happens-before edge with everything the work wrote.
    void wait() const {
        {
            const Common::WaitScope waited(mName, mName);
            mDone.wait();
        }
        mDone.get();
    }

    /// Waits `patience` at most: the whole count and `wait`'s answer where the work returned in
    /// it, and the steps made so far, short of the count, where it did not.
    Threads::JobProgress waitFor(const std::chrono::milliseconds patience) const {
        const bool finished = [&] {
            const Common::WaitScope waited(mName, mName);
            return mDone.wait_for(patience) == std::future_status::ready;
        }();
        if (finished) {
            wait();
        }
        return Threads::JobProgress::of(mMade.load(std::memory_order_relaxed), mCount, finished);
    }

private:
    std::uint32_t mCount = 0;
    Common::Label mName{ "job" };
    std::atomic<std::uint32_t> mMade{ 0 };

    /// Shared, because a shared future answers every time it is asked and a plain one once.
    std::shared_future<void> mDone;

    /// Last, so it is joined before anything the work writes goes.
    Thread mThread;
};
} // namespace Threads
