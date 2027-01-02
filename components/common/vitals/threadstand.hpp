#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include <components/common/language/cstringview.hpp>

#include "deed.hpp"

namespace Common {
/// **What a thread stands in now, as bytes that another process can read** (`threadStands`): the names stand in it, as
/// an address says nothing there. Written by its own thread, the time last, so one stopped half way stands in nothing.
struct ThreadStand {
    static constexpr std::size_t sRoleRoom = 24;
    static constexpr std::size_t sWhatRoom = 40;

    /// The system's id of the thread, and nought where the slot is nobody's.
    std::uint64_t mThread = 0;

    /// In the clock's ticks, and nought where it stands in nothing.
    std::int64_t mSince = 0;

    /// Who holds the lock it waits for, where that is known.
    std::uint64_t mByThread = 0;

    /// A `Lock`, a `Wait` or a `Call`.
    Doing mDoing = Doing::Lock;
    bool mIsIdle = false;

    // Each ends in a nought, and a longer name is cut.
    char mRole[sRoleRoom]{};
    char mWhat[sWhatRoom]{};
    char mBy[sRoleRoom]{};
};

static_assert(std::is_trivially_copyable_v<ThreadStand>);

/// Every thread's that has a slot, where they lie.
std::span<const std::byte> threadStands();

/// What the table is called in a dump, as the C string Crashpad names an annotation with.
inline constexpr CStringView sStandsAnnotation = "openmw-stands";
} // namespace Common
