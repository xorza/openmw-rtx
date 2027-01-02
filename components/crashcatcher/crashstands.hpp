#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Crash {
/// **What each thread of a game that hangs stands in, for how long and who holds it**, a line each: `drawing` first,
/// then those that wait for a lock, stand in a call, wait for a word, and run or stand in what nothing notes. Threads
/// of one kind that stand in the same are one line.
///
/// @param table a copy of `Common::threadStands()`, taken while that process stood still at `now`. Of another size it
/// is
///     no table, and says nothing.
std::vector<std::string> describeStands(
    std::span<const std::byte> table,
    std::uint64_t drawing,
    std::chrono::steady_clock::time_point now
);
} // namespace Crash
