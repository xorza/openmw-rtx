#pragma once

namespace Platform {

/// What the system needs set before anything else runs: the heap's tuning (`tuneHeap`), and the limit on files open at
/// once, as the game holds a file open for each archive and each content file with land.
void init();

} // namespace Platform
