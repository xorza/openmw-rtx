#pragma once

#include <cstdint>

#include <components/misc/result.hpp>

/// What the system has of memory for this process to take, which each system states by its own call:
/// one header over `memorylinux.cpp` and `memorywin32.cpp`.
namespace Platform
{
    /// Why the system's memory was not read.
    enum class MemoryUnread : std::uint8_t
    {
        /// The system states none: nothing to budget by, now or later.
        Unstated,

        /// The read failed this once, as a process out of descriptors fails it: the last figure read stands, where
        /// taken for a system that states nothing it unbounded every budget until the next read.
        Failed,
    };

    /// The bytes this process may still allocate before the system pages them out or refuses them: on
    /// Linux the least of the kernel's estimate (`MemAvailable`) and, where a cgroup v2 above the process caps its
    /// memory, the room any such cap leaves (`memory.max` less `memory.current`), less what of the process is in
    /// swap, which it takes back whichever of them binds (`LinuxText::lessSwap`); on Windows the least of the
    /// physical memory available and the commit the system may still charge, whose figure of what it paged out
    /// counts untouched memory with it.
    Result<std::uint64_t, MemoryUnread> availableMemory();
}
