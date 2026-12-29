#include "longestframes.hpp"

#include <format>
#include <iterator>
#include <string>

namespace RtxTool {
void LongestFrames::offer(const Rtx::FrameSpend& spend, const Seen& seen) {
    const double ms = spend.at(Rtx::Timing::Frame);
    if (!mKept.keeps(ms)) {
        return;
    }
    mKept.offer(
        LongestFrame{ .mMs = ms,
            .mEndNs = seen.mEndNs,
            .mFrame = seen.mFrame,
            .mLeg = std::string(seen.mLeg),
            .mStretches = Rtx::describeStretches(spend) }
    );
}

std::string LongestFrames::describe() const {
    if (mKept.get().empty()) {
        return {};
    }

    std::string text = "\nlongest frames, each ending at a second of the monotonic clock:\n";
    for (const LongestFrame& kept : mKept.get()) {
        std::format_to(
            std::back_inserter(text), "  {:8.1f} ms  {} frame {}, ended {}.{:09}: {}\n", kept.mMs, kept.mLeg,
            kept.mFrame, kept.mEndNs / 1'000'000'000, kept.mEndNs % 1'000'000'000, kept.mStretches
        );
    }
    return text;
}
} // namespace RtxTool
