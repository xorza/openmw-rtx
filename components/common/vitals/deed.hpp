#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

#include "label.hpp"

namespace Common {
/// What a thread did that took its time, or might have.
enum class Doing : std::uint8_t {
    /// Waited for a lock another thread held.
    Lock,

    /// Waited to be told something.
    Wait,

    /// Stood in a call to the system that may block: an open, a read.
    Call,

    /// Did one piece of work.
    Turn,

    /// Ran a batch, from its first piece to its last: once for each hand it had, so its turns' time over this is the
    /// share of the hands' time that was work.
    Batch,

    /// What a piece of work lay waiting in a queue.
    Queued,

    /// Found a queue or a pool at its bound, which takes no time.
    Full,

    /// Of `Lock`, the waits for a thread that runs only where nothing else wants a CPU.
    BehindIdle,

    /// Of `Lock`, the time its holder stood in a `Call`.
    BehindCall,
};

constexpr std::string_view nameOf(const Doing doing) {
    switch (doing) {
        case Doing::Lock:
            return "lock";
        case Doing::Wait:
            return "wait";
        case Doing::Call:
            return "call";
        case Doing::Turn:
            return "turn";
        case Doing::Batch:
            return "batch";
        case Doing::Queued:
            return "queued";
        case Doing::Full:
            return "full";
        case Doing::BehindIdle:
            return "behind idle";
        case Doing::BehindCall:
            return "behind call";
    }
    return {};
}

/// **One note, the same for a lock, a batch and a file**, so what reads them reads one thing.
// A `Label` has no default, so none of these is made without one. The check asks it where a source declares no
// constructor of this, as under Microsoft's library.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct Deed {
    Doing mDoing;
    Label mLabel;
    std::chrono::steady_clock::time_point mBegan{};
    std::chrono::nanoseconds mTook{};
    std::uint64_t mBytes = 0;

    /// Whoever notes it says what it means: the disk, which file, and where in it.
    std::optional<std::uint64_t> mSubject = std::nullopt;
    std::optional<std::uint64_t> mAt = std::nullopt;

    /// The kind of thread that held the lock or gave the word, where that is known, and how long it stood in calls
    /// meanwhile.
    std::optional<Label> mBy = std::nullopt;
    std::chrono::nanoseconds mByInCalls{};
};
} // namespace Common
