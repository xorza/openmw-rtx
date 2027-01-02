#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/common/vitals/deedlog.hpp>
#include <components/rtx/renderer/framespend.hpp>

#include "longestkept.hpp"

namespace Disk {
class FileSystem;
}

namespace RtxTool {
/// A measured frame of a stop.
struct TracedFrame {
    /// Of the stop's measured ones, from one.
    std::size_t mNumber = 0;
    std::chrono::steady_clock::time_point mEnded;
    Rtx::FrameSpend mSpend;

    double getFrameMs() const { return mSpend.at(Rtx::Timing::Frame); }

    std::chrono::steady_clock::time_point getBegan() const;
};

/// What every thread did up to the end of one frame.
struct FrameTrace {
    std::string mStop;
    TracedFrame mFrame;
    std::vector<TracedFrame> mFrames;
    std::vector<Common::LoggedDeed> mDeeds;

    /// Whether the log had already written over some of what it would hold.
    bool mIsCut = false;

    double getFrameMs() const { return mFrame.getFrameMs(); }
};

/// **What every thread did around a run's longest frames, and at its start** (`--trace`), as Chrome's JSON, which
/// Perfetto opens and `omw reads` tells the reads of.
///
/// The log is read between two stops, never on a measured frame, so it has to reach back over a stop. What it does not
/// reach is missing from the trace, which says so.
class FrameTraces {
public:
    /// How many of the longest frames, and how long before each.
    static constexpr std::size_t sFrames = 8;
    static constexpr std::chrono::seconds sBefore{ 2 };

    /// How many deeds the run's log keeps: a stop of some minutes, at 100 bytes each.
    static constexpr std::size_t sDeedsMost = 1 << 20;

    explicit FrameTraces(const Common::DeedLog& log)
        : mLog(log) {}

    /// A measured frame of the stop `stop`, which ended at `ended`.
    void frame(std::string_view stop, const Rtx::FrameSpend& spend, std::chrono::steady_clock::time_point ended);

    /// Takes the longest frames of the stop that just ended out of the log.
    void endStop();

    /// Writes `start.json`, and `frame-1.json` to `frame-8.json`, the longest first, into `folder`. The names of the
    /// files read are `game`'s.
    Result<void, std::string> write(
        Disk::FileSystem& disk,
        const std::filesystem::path& folder,
        const Disk::FileSystem& game
    ) const;

private:
    /// What the log holds from `from` to `to`.
    FrameTrace take(std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to) const;

    static std::string describe(const FrameTrace& trace, const Disk::FileSystem& game);

    const Common::DeedLog& mLog;

    /// The stop's own, in order, and the longest of them.
    std::string mStop;
    std::vector<TracedFrame> mFrames;
    LongestKept<TracedFrame, sFrames> mLongest;

    /// Everything before the run's first measured frame.
    std::optional<FrameTrace> mStart;
    LongestKept<FrameTrace, sFrames> mKept;
};
} // namespace RtxTool
