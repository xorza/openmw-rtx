#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "deed.hpp"
#include "label.hpp"
#include "timespread.hpp"

namespace Common {
/// How often, how long in all, how many bytes, and how the times spread. Only grows, so two readings' difference is
/// what was spent between them.
struct Tally {
    std::uint64_t mCount = 0;
    std::uint64_t mBytes = 0;
    std::chrono::nanoseconds mSum{};
    std::chrono::nanoseconds mLongest{};
    TimeSpread mSpread;
};

/// What one `Doing` under one name came to.
struct Tallied {
    Doing mDoing = Doing::Lock;
    Label mLabel{ "" };
    Tally mTally;
};

/// **What one kind of thread did, by what it did and its name.** Its threads add to it and any thread reads it, with no
/// lock: the hands of one kind write the same numbers, which costs little beside a wait or a read. Made once for a
/// kind, so nothing is added up or cleaned up when a thread ends.
class RoleTallies {
public:
    static constexpr std::size_t sRowsMost = 48;

    /// What is counted under a name past the last row.
    static constexpr Label sOthers{ "others" };

    RoleTallies();
    ~RoleTallies();
    RoleTallies(const RoleTallies&) = delete;
    RoleTallies& operator=(const RoleTallies&) = delete;

    void add(const Deed& deed);

    /// Adds every row as it stands to `into`, which has one for a `Doing` and a name, however many literals spelled it
    /// and however many kinds of thread were read into it.
    void read(std::vector<Tallied>& into) const;

private:
    struct Row {
        /// By the literal's address, which a compare costs nothing for. Set before the row is counted in.
        const char* mName = nullptr;
        Doing mDoing = Doing::Lock;
        Label mLabel = sOthers;

        std::atomic<std::uint64_t> mCount{ 0 };
        std::atomic<std::uint64_t> mBytes{ 0 };
        std::atomic<std::int64_t> mSum{ 0 };
        std::atomic<std::int64_t> mLongest{ 0 };
        std::array<std::atomic<std::uint32_t>, TimeSpread::sSteps> mSpread{};
    };

    Row& rowOf(Doing doing, Label label);

    /// The rows, and one for each `Doing` past them.
    std::unique_ptr<Row[]> mRows;
    std::atomic<std::size_t> mUsed{ 0 };

    /// Held to add a row alone.
    // NOLINTNEXTLINE(custom-lock-without-a-name): a named one would note its wait here.
    std::mutex mGrows;
};
} // namespace Common
