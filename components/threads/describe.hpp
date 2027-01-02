#pragma once

#include <cstddef>
#include <string>

namespace Threads {
class ThreadSystem;

/// The locks that threads stood waiting for, the longest in all first and `most` of them, over every kind of thread; or
/// nothing where none was waited for a millisecond.
std::string describeLocks(const ThreadSystem& threads, std::size_t most);
} // namespace Threads
