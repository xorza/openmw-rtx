#pragma once

#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

namespace Rtx {
struct MemoryReport;
}

namespace Vitals {
class Board;
}

namespace MWRender {
/// The process held more of the video memory than the driver allows it: the driver moves some of it out to the
/// system's, and a frame that reads it waits.
inline constexpr Vitals::Flag sVideoOverBudget{ .mName = "video-over-budget", .mWeight = Vitals::Weight::Sign };

/// What the renderer tells the vitals of its video memory, once a frame.
class VideoMemoryVitals {
public:
    explicit VideoMemoryVitals(Vitals::Board& board);

    /// A driver that states no budget leaves every figure but the content's unset.
    void tell(const Rtx::MemoryReport& memory) const;

private:
    Vitals::Figure mHeld;
    Vitals::Figure mBudget;
    Vitals::Figure mContent;

    /// What is held past the budget, which the limit judges.
    Vitals::Figure mOver;
};
} // namespace MWRender
