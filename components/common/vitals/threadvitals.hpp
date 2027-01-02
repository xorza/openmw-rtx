#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include "deed.hpp"
#include "frameshare.hpp"
#include "heldlocks.hpp"
#include "label.hpp"
#include "threadclock.hpp"

namespace Common {
class DeedLog;
class LockOrder;
class RoleTallies;
class Stretch;
class ThreadSlot;

/// **Where the calling thread notes what it waited for and did**, standing on that thread's own stack for as long as it
/// runs (`Threads::ThreadSystem`), and found from anywhere under it. A thread that a library started has none, and
/// notes nothing. One made where another stands takes its place until it goes.
class ThreadVitals {
public:
    struct Shared {
        LockOrder& mOrder;

        /// Where a run is traced.
        DeedLog* mLog = nullptr;
    };

    /// @param thread the system's id of the calling thread.
    /// @param shared what the threads that share locks with this one are handed too.
    /// @param clock this thread's, where its time is to be told apart (`takeFrameShare`): read at both ends of each
    ///     stretch, which costs about a microsecond, so for a thread that waits seldom.
    ThreadVitals(
        Label role,
        std::uint64_t thread,
        RoleTallies& tallies,
        const Shared& shared,
        ThreadClock* clock = nullptr
    );
    ~ThreadVitals();
    ThreadVitals(const ThreadVitals&) = delete;
    ThreadVitals& operator=(const ThreadVitals&) = delete;

    static ThreadVitals* ofThisThread() { return sOfThisThread; }

    /// This thread's slot, or null where it has none.
    static ThreadSlot* slotOfThisThread() { return sSlotOfThisThread; }

    HeldLocks& getHeldLocks() { return mHeldLocks; }

    void note(const Deed& deed);

    /// Where the calling thread has vitals.
    static void noteHere(const Deed& deed) {
        if (sOfThisThread != nullptr) {
            sOfThisThread->note(deed);
        }
    }

    /// What the thread's time went to since this was last asked, or since these were made. Only of one with a clock,
    /// and inside no stretch.
    FrameShare takeFrameShare();

private:
    friend class Stretch;

    /// What a thread whose time is told apart has come to.
    struct Measured {
        ThreadClock& mClock;
        ThreadMoment mBegan;
        std::uint32_t mDepth = 0;
        std::chrono::nanoseconds mNamed{};
        std::chrono::nanoseconds mInCalls{};
        std::optional<Deed> mLongestWait = std::nullopt;
        std::optional<Deed> mLongestForThread = std::nullopt;
        std::optional<Deed> mLongestCall = std::nullopt;
    };

    // Which thread asks is the answer itself, so these belong to none that could hand them on.
    static inline constinit thread_local ThreadVitals* sOfThisThread = nullptr;
    static inline constinit thread_local ThreadSlot* sSlotOfThisThread = nullptr;

    const Label mRole;
    const std::uint64_t mThread;
    RoleTallies& mTallies;
    DeedLog* const mLog;
    ThreadSlot* mSlot;
    ThreadVitals* mBefore;

    /// The innermost it stands in.
    Stretch* mStretch = nullptr;
    HeldLocks mHeldLocks;
    std::optional<Measured> mMeasured;
};

/// **A stretch in which the thread stands still or may**, a `Lock`, a `Wait` or a `Call`, noted as it ends.
class Stretch {
public:
    /// @param on the thread it stands for, where one is known.
    Stretch(Doing doing, Label label, const ThreadSlot* on = nullptr);
    ~Stretch();
    Stretch(const Stretch&) = delete;
    Stretch& operator=(const Stretch&) = delete;

    /// Who gave the word it waited for, known once it came.
    void setBy(Label role);

    void setBytes(const std::uint64_t bytes) { mDeed.mBytes = bytes; }

    void setSubject(const std::uint64_t subject) { mDeed.mSubject = subject; }

    void setAt(const std::uint64_t at) { mDeed.mAt = at; }

private:
    void tellSlot() const;

    ThreadVitals* mVitals;
    Stretch* mOuter = nullptr;
    const ThreadSlot* mOn;
    std::chrono::nanoseconds mOnInCalls{};
    bool mOnIsIdle = false;
    Deed mDeed;

    /// Of a thread whose time is told apart.
    ThreadMoment mBegan;
};

/// **A stretch of work**, noted as it ends: a `Turn` or a `Batch`. No state of the thread, which runs, waits and reads
/// within it.
class WorkScope {
public:
    WorkScope(Doing doing, Label label);
    ~WorkScope();
    WorkScope(const WorkScope&) = delete;
    WorkScope& operator=(const WorkScope&) = delete;

private:
    Deed mDeed;
};

/// A piece of work asked for at `asked` was taken from `queue` now.
void noteTaken(Label queue, std::chrono::steady_clock::time_point asked);

/// A wait that is no lock's and no `Condition`'s: the card, a future, a sleep.
class WaitScope : public Stretch {
public:
    explicit WaitScope(const Label what)
        : Stretch(Doing::Wait, what) {}

    /// On a thread of the role `on`.
    WaitScope(const Label what, const Label on)
        : WaitScope(what) {
        setBy(on);
    }
};
} // namespace Common
