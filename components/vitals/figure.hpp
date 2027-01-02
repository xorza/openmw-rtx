#pragma once

#include <atomic>
#include <cstdint>

namespace Vitals {
enum class Unit : std::uint8_t { Number, Bytes, Milliseconds, Share };

enum class Kind : std::uint8_t {
    /// As it is now.
    Level,

    /// Only grows: kept in the history, and judged, as so much a second. A `Share` that grows is seconds, and so much
    /// of them a second is a share of the time.
    Total,
};

/// One number on the board, written by one thread. Its board outlives it.
class Figure {
public:
    void set(const double value) const { std::atomic_ref(*mValue).store(value, std::memory_order_relaxed); }

private:
    friend class Board;

    explicit Figure(double& value)
        : mValue(&value) {}

    double* mValue;
};
} // namespace Vitals
