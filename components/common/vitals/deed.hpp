#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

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

    /// Ran a batch, from its first piece to its last.
    Batch,

    /// What a piece of work lay waiting in a queue.
    Queued,

    /// Found a queue or a pool at its bound.
    Full,

    /// Of `Lock`, the waits for a thread that runs only where nothing else wants a CPU.
    BehindIdle,

    /// Of `Lock`, the time its holder stood in a `Call`.
    BehindCall,
};

/// **One note, the same for a lock, a batch and a file**, so what reads them reads one thing.
struct Deed {
    Doing mDoing;
    Label mLabel;
    std::chrono::steady_clock::time_point mBegan{};
    std::chrono::nanoseconds mTook{};
    std::uint64_t mBytes = 0;

    /// The kind of thread that held the lock or gave the word, where that is known, and how long it stood in calls
    /// meanwhile.
    std::optional<Label> mBy = std::nullopt;
    std::chrono::nanoseconds mByInCalls{};
};
} // namespace Common
