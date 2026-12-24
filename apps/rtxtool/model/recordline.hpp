#pragma once

#include <string>

#include "counters.hpp"
#include "placefigures.hpp"

namespace RtxTool
{
    /// **A place's line of the record** (`recordHeaderLine`), its line break its last.
    ///
    /// `spent` is what the place's counts grew by since the place before's (`RunRecord::spentAt`): written, and not
    /// the counts, so that a reader differences nothing and no key means one thing at the first place and another
    /// after it.
    std::string recordPlaceLine(const BenchPlace& place, const Counters& spent);
}
