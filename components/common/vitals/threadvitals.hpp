#pragma once

#include <chrono>
#include <optional>

#include "deed.hpp"
#include "label.hpp"

namespace Common {
class RoleTallies;
class ThreadSlot;

/// **Where the calling thread notes what it waited for and did**, standing on that thread's own stack for as long as it
/// runs (`Threads::ThreadSystem`), and found from anywhere under it. A thread that a library started has none, and
/// notes nothing. One made where another stands takes its place until it goes.
class ThreadVitals {
public:
    ThreadVitals(Label role, RoleTallies& tallies);
    ~ThreadVitals();
    ThreadVitals(const ThreadVitals&) = delete;
    ThreadVitals& operator=(const ThreadVitals&) = delete;

    static ThreadVitals* ofThisThread() { return sOfThisThread; }

    /// This thread's slot, or null where it has none.
    static ThreadSlot* slotOfThisThread() { return sSlotOfThisThread; }

    void note(const Deed& deed);

private:
    friend class Stretch;

    // Which thread asks is the answer itself, so these belong to none that could hand them on.
    static inline constinit thread_local ThreadVitals* sOfThisThread = nullptr;
    static inline constinit thread_local ThreadSlot* sSlotOfThisThread = nullptr;

    RoleTallies& mTallies;
    ThreadSlot* mSlot;
    ThreadVitals* mBefore;
};

/// **A stretch in which the thread stands still or may**, noted as it ends.
class Stretch {
public:
    /// @param on the thread it stands for, where one is known.
    Stretch(Doing doing, Label label, const ThreadSlot* on = nullptr);
    ~Stretch();
    Stretch(const Stretch&) = delete;
    Stretch& operator=(const Stretch&) = delete;

    /// Who gave the word it waited for, known once it came.
    void setBy(const Label role) { mDeed.mBy = role; }

private:
    ThreadVitals* mVitals;
    const ThreadSlot* mOn;
    std::chrono::nanoseconds mOnInCalls{};
    bool mOnIsIdle = false;
    Deed mDeed;
};

/// A wait that is no lock's and no `Condition`'s: the card, a future, a sleep.
class WaitScope : public Stretch {
public:
    explicit WaitScope(const Label what, const std::optional<Label> on = std::nullopt)
        : Stretch(Doing::Wait, what) {
        if (on.has_value()) {
            setBy(*on);
        }
    }
};
} // namespace Common
