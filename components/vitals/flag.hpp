#pragma once

#include <cstdint>

#include <components/common/vitals/label.hpp>

namespace Vitals {
enum class Weight : std::uint8_t {
    /// Something is broken: wrong, failed or lost.
    Fault,

    /// A player feels it.
    Cost,

    /// Neither, and it may be the reason for one that follows.
    Sign,
};

/// How the log tells of it.
enum class Said : std::uint8_t {
    /// The first time for each subject.
    Once,

    /// The worst of each ten seconds.
    TenSeconds,

    /// Whoever raised it has logged it.
    Already,
};

/// What may be raised on the board, declared by whoever raises it, beside its code. Each library lists its own.
struct Flag {
    Common::Label mName = "";
    Weight mWeight = Weight::Sign;
    Said mSaid = Said::Once;
};
} // namespace Vitals
