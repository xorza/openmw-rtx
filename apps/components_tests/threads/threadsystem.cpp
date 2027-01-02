#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/platform/thread.hpp>
#include <components/testing/bound.hpp>
#include <components/testing/death.hpp>
#include <components/threads/describe.hpp>
#include <components/threads/rolefigures.hpp>
#include <components/threads/thread.hpp>
#include <components/threads/threadsystem.hpp>

namespace Threads {
namespace {
/// Every index runs exactly once, whichever hand took it.
TEST(ThreadSystemTest, everyIndexRunsOnceAndTheRunWaitsForAllOfThem) {
    Threads::ThreadSystem threads(2);
    constexpr std::size_t count = 64;
    std::vector<std::atomic<std::int32_t>> ran(count);

    threads.runInParallel(
        "parallel", count, Hands::Every, Priority::Normal, std::stop_token{}, [] { return 0; },
        [&](std::size_t at) { ++ran[at]; }
    );

    for (std::size_t at = 0; at < count; ++at) {
        EXPECT_EQ(ran[at].load(), 1) << "index " << at;
    }
}

/// The first throw is what comes back, and every other index still runs.
///
/// Index nought throws and the rest count themselves, so the count proves the run was not
/// abandoned at the throw.
TEST(ThreadSystemTest, theFirstThrowComesBackAndTheRestOfTheBatchStillRuns) {
    Threads::ThreadSystem threads(2);
    constexpr std::size_t count = 32;
    std::atomic<std::size_t> ran{ 0 };

    const auto run = [&] {
        threads.runInParallel(
            "parallel", count, Hands::Every, Priority::Normal, std::stop_token{}, [] { return 0; },
            [&](std::size_t at) {
                if (at == 0) {
                    throw std::runtime_error("nought");
                }

                ++ran;
            }
        );
    };

    EXPECT_THROW(run(), std::runtime_error);
    EXPECT_EQ(ran.load(), count - 1);
}

/// A body with state of its own: each copy counts the turns it took and adds them to the
/// total when the hand it belongs to is done with it.
struct Counting {
    explicit Counting(std::atomic<std::size_t>& total)
        : mTotal(&total) {}

    /// **The count is not copied.** A copy is made before the hand it is for has run, so it
    /// starts from nothing and reports only what it went on to do.
    Counting(const Counting& other)
        : mTotal(other.mTotal) {}

    Counting& operator=(const Counting&) = delete;

    ~Counting() { mTotal->fetch_add(mMine); }

    /// Read, let the other hands in, then write. **Its own field, so nothing here is owed
    /// a lock** — and the gap is what makes a body two hands shared lose what it counted
    /// every time rather than once in a while.
    void operator()(std::size_t) {
        const std::size_t was = mMine;
        std::this_thread::yield();
        mMine = was + 1;
    }

    std::atomic<std::size_t>* mTotal;
    std::size_t mMine = 0;
};

/// Each hand runs its own copy of the body, so a body that keeps state is not a race.
///
/// **One callable invoked from every hand at once is undefined**, and nothing in the type
/// system says so: a body whose `operator()` is const hides it, which is what every caller
/// here happens to pass. The unlocked `++mMine` below is the statement of the contract, and
/// the sum is exact only where no two hands shared the object it belongs to.
TEST(ThreadSystemTest, eachHandRunsItsOwnCopyOfTheBody) {
    Threads::ThreadSystem threads(2);
    constexpr std::size_t count = 64;
    std::atomic<std::size_t> counted{ 0 };

    threads.runInParallel(
        "parallel", count, Hands::Every, Priority::Normal, std::stop_token{}, [] { return 0; }, Counting(counted)
    );

    EXPECT_EQ(counted.load(), count) << "the hands shared one body and lost what it counted";
}

/// Nothing to do is not a thread.
TEST(ThreadSystemTest, aRunOfNothingStartsNothing) {
    Threads::ThreadSystem threads(2);
    std::atomic<std::size_t> equipped{ 0 };

    threads.runInParallel(
        "parallel", 0, Hands::Every, Priority::Normal, std::stop_token{}, [&] { return ++equipped; },
        [](std::size_t) { FAIL() << "a body ran for no index"; }
    );

    EXPECT_EQ(equipped.load(), 0u);
}

/// **A stop asked of the caller's thread ends the batch early.** A million indices of a
/// millisecond each would take minutes; the stop comes after the first, and the batch comes
/// back with most of it never run.
TEST(ThreadSystemTest, aStopEndsTheBatchEarly) {
    Threads::ThreadSystem threads(2);
    constexpr std::size_t count = 1'000'000;
    std::atomic<std::size_t> ran{ 0 };
    std::atomic<bool> returned{ false };

    Thread runner = threads.start("runner", Priority::Normal, [&](const std::stop_token& stop) {
        threads.runInParallel(
            "parallel", count, Hands::Every, Priority::Normal, stop, [] { return 0; },
            [&](std::size_t) {
                ++ran;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        );
        returned = true;
    });
    for (const TestingOpenMW::WaitBound bound(TestingOpenMW::sHandOverPatience); ran == 0;) {
        ASSERT_FALSE(bound.passed()) << "the batch never began";
        std::this_thread::yield();
    }

    runner = Thread();
    EXPECT_TRUE(returned);
    EXPECT_LT(ran.load(), count) << "the batch ran whole past the stop";
}

/// **The caller is one of the hands**, so a batch never leaves the thread that asked for it
/// idle. Every other hand holds its first index until the caller has taken one, so the
/// others cannot run the batch out before the caller starts, however the system schedules
/// them: a hand held a millisecond an index left the caller none under a loaded machine.
TEST(ThreadSystemTest, theCallerIsOneOfTheHands) {
    Threads::ThreadSystem threads(4);
    constexpr std::size_t count = 16;
    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<std::size_t> byCaller{ 0 };

    threads.runInParallel(
        "parallel", count, Hands::Every, Priority::Normal, std::stop_token{}, [] { return 0; },
        [&](std::size_t) {
            if (std::this_thread::get_id() == caller) {
                ++byCaller;
                return;
            }
            for (const TestingOpenMW::WaitBound bound(TestingOpenMW::sHandOverPatience);
                byCaller == 0 && !bound.passed();) {
                std::this_thread::yield();
            }
        }
    );

    EXPECT_GT(byCaller.load(), 0u);

    // **Half the hands, and at least one**: no more threads than half the processors take
    // an index, the caller among them.
    std::mutex held;
    std::set<std::thread::id> hands;
    threads.runInParallel(
        "parallel", count, Hands::Half, Priority::Normal, std::stop_token{}, [] { return 0; },
        [&](std::size_t) {
            {
                const std::scoped_lock hold(held);
                hands.insert(std::this_thread::get_id());
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    );

    EXPECT_EQ(hands.count(caller), 1u);
    EXPECT_LE(hands.size(), 2u);
}

TEST(ThreadSystemTest, theHandsAreAShareOfTheCpusAndNoMoreThanTheWork) {
    struct Row {
        std::size_t mCpus;
        std::size_t mEvery;
        std::size_t mAllButOne;
        std::size_t mHalf;
    };

    constexpr std::array rows{
        Row{ .mCpus = 9, .mEvery = 9, .mAllButOne = 8, .mHalf = 4 },
        Row{ .mCpus = 2, .mEvery = 2, .mAllButOne = 1, .mHalf = 1 },
        Row{ .mCpus = 1, .mEvery = 1, .mAllButOne = 1, .mHalf = 1 },
    };
    for (const Row& row : rows) {
        const ThreadSystem threads(row.mCpus);
        EXPECT_EQ(threads.countHands(Hands::Every, sAnyAmount), row.mEvery) << row.mCpus;
        EXPECT_EQ(threads.countHands(Hands::AllButOne, sAnyAmount), row.mAllButOne) << row.mCpus;
        EXPECT_EQ(threads.countHands(Hands::Half, sAnyAmount), row.mHalf) << row.mCpus;
        for (const Hands hands : { Hands::Every, Hands::AllButOne, Hands::Half }) {
            EXPECT_EQ(threads.countHands(hands, 1), 1u);
            EXPECT_EQ(threads.countHands(hands, 0), 0u);
        }
    }
    EXPECT_EQ(ThreadSystem(9).countHands(Hands::Every, 5), 5u);
}

/// Waits until `count` is `wanted`, and says whether it came to it in time.
bool comesTo(const std::atomic<std::size_t>& count, const std::size_t wanted) {
    for (const TestingOpenMW::WaitBound bound(TestingOpenMW::sHandOverPatience); count != wanted;) {
        if (bound.passed()) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

/// Each of four hands of eight CPUs' half is told its own number, under the crew's name.
TEST(ThreadSystemTest, aCrewsHandsAreNumberedFromNought) {
    ThreadSystem threads(8);
    std::array<std::atomic<std::size_t>, 4> started{};
    std::array<std::string, 4> names;
    {
        const Crew crew = threads.startCrew("crew", Hands::Half, sAnyAmount, [&](const std::size_t hand, const auto&) {
            names.at(hand) = Platform::nameOfThisThread();
            ++started.at(hand);
        });
    }
    for (std::size_t hand = 0; hand < started.size(); ++hand) {
        EXPECT_EQ(started[hand], 1u) << "hand " << hand;
        EXPECT_EQ(names[hand], "crew") << "hand " << hand;
    }
}

/// **Every hand is asked to stop before the first is joined**: three that each, once stopped, wait until all three
/// have been. Joined one at a time, the first would wait for a stop the second was never asked. So for a crew that goes
/// and for one another is put in place of.
TEST(ThreadSystemTest, everyHandOfACrewIsAskedToStopBeforeAnyIsJoined) {
    ThreadSystem threads(3);
    for (const bool isReplaced : { false, true }) {
        std::atomic<std::size_t> stopped{ 0 };
        std::atomic<std::size_t> waitedOut{ 0 };
        {
            Crew crew
                = threads.startCrew("hand", Hands::Every, sAnyAmount, [&](std::size_t, const std::stop_token& stop) {
                      while (!stop.stop_requested()) {
                          std::this_thread::yield();
                      }
                      ++stopped;
                      if (!comesTo(stopped, 3)) {
                          ++waitedOut;
                      }
                  });
            if (isReplaced) {
                crew = Crew();
                EXPECT_EQ(stopped, 3u) << "the crew before outlived the one put in its place";
            }
        }
        EXPECT_EQ(stopped, 3u);
        EXPECT_EQ(waitedOut, 0u) << "a hand was joined before the others were asked to stop";
    }
}

/// A thread put in the place of another ends it first, and one that is none was never started.
TEST(ThreadSystemTest, aThreadIsStoppedAndJoinedAsItIsAssignedOver) {
    ThreadSystem threads(1);
    std::atomic<std::size_t> ended{ 0 };
    const auto work = [&](const std::stop_token& stop) {
        while (!stop.stop_requested()) {
            std::this_thread::yield();
        }
        ++ended;
    };
    Thread thread;
    EXPECT_FALSE(thread.isStarted());
    thread = threads.start("first", Priority::Normal, work);
    EXPECT_TRUE(thread.isStarted());
    thread = threads.start("second", Priority::Normal, work);
    EXPECT_EQ(ended, 1u);
    thread.requestStop();
    EXPECT_TRUE(comesTo(ended, 2)) << "a stop asked without a wait never came";
    EXPECT_TRUE(thread.isStarted());
    thread = Thread();
    EXPECT_FALSE(thread.isStarted());
}

TEST(ThreadSystemTest, aThreadThatOutlivesTheSystemIsNamedABug) {
    TestingOpenMW::expectAssertDies(
        [] {
            auto threads = std::make_unique<ThreadSystem>(1);
            const Thread thread = threads->start("late", Priority::Normal, [](const std::stop_token& stop) {
                while (!stop.stop_requested()) {
                    std::this_thread::yield();
                }
            });
            threads.reset();
        },
        "a thread outlived what started it"
    );
}

/// **What a hand's equipment throws comes back as a body's would**, and that hand takes no
/// index while the others take every one. The caller's equipment is the one that throws.
TEST(ThreadSystemTest, aThrowFromAHandsEquipmentComesBack) {
    Threads::ThreadSystem threads(2);
    constexpr std::size_t count = 64;
    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<std::size_t> ran{ 0 };

    const auto run = [&] {
        threads.runInParallel(
            "parallel", count, Hands::Every, Priority::Normal, std::stop_token{},
            [caller] {
                if (std::this_thread::get_id() == caller) {
                    throw std::runtime_error("unequipped");
                }
                return 0;
            },
            [&](std::size_t) { ++ran; }
        );
    };

    EXPECT_THROW(run(), std::runtime_error);
    EXPECT_EQ(ran.load(), count);
}

/// What `threads` holds of the kind `name`, or nothing where it had none.
std::optional<RoleFigures> roleOf(const ThreadSystem& threads, const Common::Label name) {
    std::vector<RoleFigures> roles;
    threads.read(roles);
    const auto role = std::ranges::find(roles, name, &RoleFigures::mRole);
    return role == roles.end() ? std::nullopt : std::optional(*role);
}

/// **Threads of one name are one kind**, a batch's hands among them, and the thread that made the system is its own:
/// how many there were, how many there are, and how long those that ended ran.
TEST(ThreadSystemTest, threadsOfOneNameAreCountedTogether) {
    ThreadSystem threads(4);
    ASSERT_TRUE(roleOf(threads, "main").has_value());
    EXPECT_EQ(roleOf(threads, "main")->mAlive, 0u) << "it started none of them";
    EXPECT_FALSE(roleOf(threads, "hand").has_value());

    std::binary_semaphore stands(0);
    std::binary_semaphore ends(0);
    Thread waiting = threads.start("hand", Priority::Normal, [&] {
        stands.release();
        ends.acquire();
    });
    stands.acquire();
    EXPECT_EQ(roleOf(threads, "hand")->mAlive, 1u);
    EXPECT_EQ(roleOf(threads, "hand")->mRan, std::chrono::nanoseconds::zero());
    ends.release();
    waiting = Thread();

    threads.runInParallel(
        "hand", 3, Hands::Every, Priority::Normal, std::stop_token(), [] { return 0; }, [](std::size_t) {}
    );
    EXPECT_EQ(roleOf(threads, "hand")->mAlive, 0u);
    EXPECT_EQ(roleOf(threads, "hand")->mStarted, 3u) << "one, and two beside the caller";
    EXPECT_GT(roleOf(threads, "hand")->mRan, std::chrono::nanoseconds::zero());
}

/// **The locks waited for longest are said, the longest in all first**, over every kind of thread, and no more than
/// were asked for. Less than a millisecond in all is not worth saying.
TEST(ThreadSystemTest, theLocksWaitedForLongestAreSaid) {
    ThreadSystem threads(4);
    EXPECT_EQ(describeLocks(threads, 5), "");

    Common::ThreadVitals& own = *Common::ThreadVitals::ofThisThread();
    using std::chrono::microseconds;
    const auto wait = [&](const Common::Label name, const microseconds took) {
        own.note({ .mDoing = Common::Doing::Lock, .mLabel = name, .mTook = took });
    };
    wait("short", microseconds(999));
    wait("some", microseconds(2000));
    wait("long", microseconds(3000));
    wait("long", microseconds(1500));
    own.note({ .mDoing = Common::Doing::BehindCall, .mLabel = "long", .mTook = microseconds(2500) });
    own.note({ .mDoing = Common::Doing::Wait, .mLabel = "a wait", .mTook = microseconds(90000) });
    threads.start("other", Priority::Normal, [&] {
        Common::ThreadVitals::ofThisThread()->note(
            { .mDoing = Common::Doing::Lock, .mLabel = "some", .mTook = microseconds(1000) }
        );
    });

    const std::string longest = "\"long\" 2 times for 4.5 ms, 3.0 at the longest, 2.5 of it behind a file";
    EXPECT_EQ(describeLocks(threads, 5), longest + "; \"some\" 2 times for 3.0 ms, 2.0 at the longest");
    EXPECT_EQ(describeLocks(threads, 1), longest);
}
} // namespace
} // namespace Threads
