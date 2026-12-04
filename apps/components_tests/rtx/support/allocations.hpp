#pragma once

#include <cstddef>

namespace Rtx::Testing
{
    /// How many times the calling thread has been to the heap for a C++ object.
    ///
    /// Counted by replacing the global `operator new` in the one translation unit that defines this, so
    /// every allocation any of this code makes is here, the standard library's included.
    ///
    /// **The calling thread's and no other's**, because a test measures the code it called and a frame's
    /// path runs on one thread: counted for the whole process, a walk beside the ring's cell reader took
    /// that thread's reads for its own. **Not `malloc`**, which would also catch the driver's own
    /// allocations, noise a guard has no use for.
    std::size_t getAllocationCount();

    /// The bytes those allocations asked for, together: what a container asks of `std::allocator` for a node, which
    /// no interface of its own states.
    std::size_t getAllocatedBytes();

    /// How many times `run` went to the heap on the calling thread (`getAllocationCount`).
    template <class Run>
    std::size_t allocationsIn(Run&& run)
    {
        const std::size_t before = getAllocationCount();
        run();
        return getAllocationCount() - before;
    }

    /// The bytes `run` asked of the heap on the calling thread (`getAllocatedBytes`).
    template <class Run>
    std::size_t allocatedBytesIn(Run&& run)
    {
        const std::size_t before = getAllocatedBytes();
        run();
        return getAllocatedBytes() - before;
    }
}
