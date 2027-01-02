#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <components/common/locking/mutex.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/deedlog.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/lockorder.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadclock.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/platform/thread.hpp>

#include "crew.hpp"
#include "rolefigures.hpp"
#include "thread.hpp"

namespace Threads {
/// How many threads a batch runs on.
enum class Hands : std::uint8_t {
    /// One for each processor.
    Every,

    /// All but one, and at least one: work behind a loading screen, which the main thread draws.
    AllButOne,

    /// Half of them, and at least one: work behind a running game, which keeps the other half.
    Half,
};

enum class Priority : std::uint8_t {
    Normal,

    /// Only where nothing else wants a CPU (`Platform::lowerThisThreadToIdle`). A refusal is logged.
    Idle,
};

/// The amount of work where it is not known as its hands start, as a queue's.
inline constexpr std::size_t sAnyAmount = std::numeric_limits<std::size_t>::max();

/// **What every thread is started by** (`docs/architecture.md`, "Threads"): made by a program's `main`, handed down by
/// constructors, and gone after the last thread. Called from any thread.
///
/// **Each of its threads, and the one that made it, notes what it waited for and did** (`Common::ThreadVitals`,
/// `docs/vitals.md`), and what threads of one name did is counted together.
class ThreadSystem {
public:
    /// @param cpus how many CPUs the process may use (`Platform::Process::usableCpuCount`).
    /// @param log where a traced run keeps its deeds, which outlives this.
    explicit ThreadSystem(std::size_t cpus, Common::DeedLog* log = nullptr);

    /// On the thread that made it. Asserts that every thread it started has ended.
    ~ThreadSystem();

    ThreadSystem(const ThreadSystem&) = delete;
    ThreadSystem& operator=(const ThreadSystem&) = delete;

    /// `work`, handed its `std::stop_token` where it takes one, on a thread named `name`: one that waits most of its
    /// life, and so costs no CPU. What keeps one busy is a crew's.
    template <class Work>
    Thread start(const Common::Label name, const Priority priority, Work work) {
        return Thread(spawn(name.getText(), roleOf(name), priority, std::move(work)));
    }

    /// How many hands a crew of `hands` gets for `count` pieces of work, of which none takes more than one: none for
    /// none.
    std::size_t countHands(Hands hands, std::size_t count) const;

    /// `work(hand, stop)` on `countHands(hands, count)` threads, all named `name`, each with its own copy of it and its
    /// own number from nought: for work that keeps a CPU busy until it is done.
    template <class Work>
    Crew startCrew(const Common::Label name, const Hands hands, const std::size_t count, const Work& work) {
        std::vector<std::jthread> threads(countHands(hands, count));
        Role& role = roleOf(name);
        for (std::size_t at = 0; at < threads.size(); ++at) {
            threads[at]
                = spawn(name.getText(), role, Priority::Normal, [at, work](const std::stop_token& stop) mutable {
                      work(at, stop);
                  });
        }
        return Crew(std::move(threads));
    }

    /// Runs `body(index)` for every index below `count`, over as many hands as there is work for, the
    /// calling thread among them, and comes back when the last of them is done. One shot. A hand takes the
    /// next index whenever it is free. The first exception is rethrown and every index is still attempted,
    /// because a caller that asked for a batch wants to know about the batch. Each hand gets its own copy of
    /// both callables, as the standard's parallel algorithms do.
    ///
    /// @param name what the hands' threads are called, numbered from one; the caller keeps its own.
    /// @param hands how many threads the batch may take.
    /// @param priority what every hand runs at. **At `Priority::Idle` the calling thread is lowered with the others and
    ///        stays so**, as no system lets a thread without rights raise itself again.
    /// @param stop where a stop asked of the caller's thread reaches: no hand takes another index once it is
    ///        asked, and the batch comes back with what was done.
    /// @param equip what each hand holds for as long as it runs, built and destroyed on that hand's own
    ///        thread — how a backend files a validation message under the thread that asked for the work.
    ///        What it throws is kept as a body's is, and that hand takes no index.
    template <class Equip, class Body>
    void runInParallel(
        const Common::Label name,
        const std::size_t count,
        const Hands hands,
        const Priority priority,
        const std::stop_token& stop,
        Equip equip,
        const Body& body
    ) {
        if (count == 0) {
            return;
        }

        std::atomic<std::size_t> next{ 0 };
        Mutex kept{ "parallel run" };
        std::exception_ptr failed;

        const auto keep = [&] {
            const std::scoped_lock hold(kept);
            if (failed == nullptr) {
                failed = std::current_exception();
            }
        };

        const auto hand = [&next, &keep, &stop, count, name](Equip ownEquip, Body ownBody) {
            try {
                // Held for the hand's whole run and read by nothing: what it is for is its life.
                [[maybe_unused]] const auto held = ownEquip();

                for (std::size_t index = next++; index < count && !stop.stop_requested(); index = next++) {
                    const Common::WorkScope worked(Common::Doing::Turn, name);
                    try {
                        ownBody(index);
                    } catch (...) {
                        keep();
                    }
                }
            } catch (...) {
                keep();
            }
        };

        {
            const std::size_t taken = countHands(hands, count);
            const BatchNote noted(name, taken);

            Role& role = roleOf(name);
            std::vector<std::jthread> others;
            others.reserve(taken - 1);
            for (std::size_t at = 1; at < taken; ++at) {
                others.push_back(spawn(std::format("{} {}", name.getText(), at), role, priority, [&hand, equip, body] {
                    hand(equip, body);
                }));
            }

            takePriority(priority);
            hand(equip, body);
        }

        if (failed != nullptr) {
            std::rethrow_exception(failed);
        }
    }

    /// Where its threads' deeds are kept, in a traced run.
    const Common::DeedLog* getDeedLog() const { return mLog; }

    /// Every kind of thread there was so far, in the order of their first.
    void read(std::vector<RoleFigures>& into) const;

    static constexpr std::size_t sRolesMost = 64;

private:
    struct Role {
        explicit Role(const Common::Label name)
            : mName(name) {}

        const Common::Label mName;
        Common::RoleTallies mTallies;
        std::atomic<std::uint32_t> mAlive{ 0 };
        std::atomic<std::uint32_t> mStarted{ 0 };
        std::atomic<std::int64_t> mRan{ 0 };

        /// Below nought where the system does not say.
        std::atomic<std::int64_t> mReady{ -1 };
    };

    /// A batch of `hands`, noted as it ends, by the thread that asked for it.
    class BatchNote {
    public:
        BatchNote(Common::Label name, std::size_t hands);
        ~BatchNote();
        BatchNote(const BatchNote&) = delete;
        BatchNote& operator=(const BatchNote&) = delete;

    private:
        Common::Label mName;
        std::size_t mHands;
        std::chrono::steady_clock::time_point mBegan;
    };

    /// The role of threads named `name`, made at the first. Past `sRolesMost` all are one.
    Role& roleOf(Common::Label name);

    /// A thread that notes for its role, from its first line to its last.
    class Noting {
    public:
        Noting(Role& role, const Common::ThreadVitals::Shared& shared);
        ~Noting();
        Noting(const Noting&) = delete;
        Noting& operator=(const Noting&) = delete;

    private:
        Role& mRole;
        Common::ThreadVitals mVitals;
    };

    /// A thread counted as running, from before it starts until what it runs is destroyed, which is before its join
    /// returns; and not where the system refused to start it.
    class Running {
    public:
        explicit Running(std::atomic<std::size_t>& count)
            : mCount(&count) {
            mCount->fetch_add(1, std::memory_order_relaxed);
        }

        Running(Running&& other) noexcept
            : mCount(std::exchange(other.mCount, nullptr)) {}

        Running& operator=(Running&&) = delete;
        Running(const Running&) = delete;
        Running& operator=(const Running&) = delete;

        ~Running() {
            if (mCount != nullptr) {
                mCount->fetch_sub(1, std::memory_order_release);
            }
        }

    private:
        std::atomic<std::size_t>* mCount;
    };

    /// Puts the calling thread at `priority`, or says why the system would not.
    static void takePriority(Priority priority);

    template <class Work>
    std::jthread spawn(const std::string_view name, Role& role, const Priority priority, Work work) {
        return Platform::startThread(
            name,
            [running = Running(mRunning), &role,
                shared = Common::ThreadVitals::Shared{ .mOrder = mLockOrder, .mLog = mLog }, priority,
                work = std::move(work)](const std::stop_token& stop) mutable {
                const Noting noting(role, shared);
                takePriority(priority);
                if constexpr (std::is_invocable_v<Work&, const std::stop_token&>) {
                    work(stop);
                } else {
                    work();
                }
            }
        );
    }

    const std::size_t mCpus;
    std::atomic<std::size_t> mRunning{ 0 };

    mutable Mutex mRolesMutex{ "kinds of thread" };
    std::vector<std::unique_ptr<Role>> mRoles;

    /// Of the locks that its threads take, this one's own among them.
    Common::LockOrder mLockOrder;

    Common::DeedLog* const mLog;

    std::unique_ptr<Common::ThreadClock> mOwnClock;

    /// The thread that made this, which draws the frames: its time is told apart.
    Common::ThreadVitals mOwn;
};
} // namespace Threads
