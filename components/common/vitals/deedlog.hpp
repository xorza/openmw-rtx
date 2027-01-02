#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "deed.hpp"
#include "label.hpp"

namespace Common {
/// A deed, and the thread that noted it.
struct LoggedDeed {
    std::uint64_t mThread = 0;
    Label mRole = "";
    Deed mDeed{ .mDoing = Doing::Lock, .mLabel = "" };
};

/// **The last deeds of every thread, each whole**, for a run that asks for a trace (`docs/vitals.md`): the tallies say
/// how long and how often, and this says when. A ring that any thread adds to with no lock, the oldest written over.
class DeedLog {
public:
    /// @param most how many it keeps, about a hundred bytes each.
    explicit DeedLog(std::size_t most);
    ~DeedLog();
    DeedLog(const DeedLog&) = delete;
    DeedLog& operator=(const DeedLog&) = delete;

    /// A deed whose place another thread still writes, held up since the ring was there last, is dropped: two writers
    /// in one place would leave a deed made of both.
    void add(std::uint64_t thread, Label role, const Deed& deed);

    /// Those that touched the time from `from` to `to`, in the order they were noted, put into `into`. One that another
    /// thread is writing, or is written over meanwhile, is left out.
    void read(
        std::chrono::steady_clock::time_point from,
        std::chrono::steady_clock::time_point to,
        std::vector<LoggedDeed>& into
    ) const;

    /// How many were written over so far.
    std::uint64_t countLost() const;

private:
    /// **A count beside what it guards**: `sWriting` while the one thread that claimed it writes, and one past the
    /// deed's number once it is whole. Everything in it is atomic, as a reader may look while a writer comes round.
    struct Entry {
        std::atomic<std::uint64_t> mWhole{ 0 };
        std::atomic<std::uint64_t> mThread{ 0 };
        std::atomic<Label> mRole{ Label("") };
        std::atomic<Doing> mDoing{ Doing::Lock };
        std::atomic<Label> mLabel{ Label("") };
        std::atomic<std::int64_t> mBegan{ 0 };
        std::atomic<std::int64_t> mTook{ 0 };
        std::atomic<std::uint64_t> mBytes{ 0 };
        std::atomic<std::uint64_t> mSubject{ sNone };
        std::atomic<std::uint64_t> mAt{ sNone };
        std::atomic<Label> mBy{ Label("") };
        std::atomic<std::int64_t> mByInCalls{ 0 };
    };

    static constexpr std::uint64_t sWriting = ~std::uint64_t{ 0 };
    static constexpr std::uint64_t sNone = ~std::uint64_t{ 0 };

    const std::size_t mMost;
    std::unique_ptr<Entry[]> mEntries;
    std::atomic<std::uint64_t> mNext{ 0 };
};
} // namespace Common
