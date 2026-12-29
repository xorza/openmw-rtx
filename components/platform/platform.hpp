#pragma once

namespace Platform
{

/// What the system needs set before anything else runs: the heap's tuning (`tuneHeap`),
/// and on Windows the limit on files open at once.
void init();

} // namespace Platform
