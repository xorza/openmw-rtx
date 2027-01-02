#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <components/rtx/renderer/framespend.hpp>
#include <components/threads/rolefigures.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

namespace Rtx {
struct Refusal;
}

namespace Common {
struct FrameShare;
}

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace Vitals {
class Board;
}

namespace MWRender {
struct FrameReport;

/// A slow frame that took half as long again as the frame before it, by the stretch that led it.
inline constexpr Vitals::Flag sHitch{
    .mName = "hitch",
    .mWeight = Vitals::Weight::Cost,
    .mSaid = Vitals::Said::TenSeconds,
};

/// Any other slow frame.
inline constexpr Vitals::Flag sSlowFrames{
    .mName = "slow-frames",
    .mWeight = Vitals::Weight::Cost,
    .mSaid = Vitals::Said::TenSeconds,
};

/// A shown texture drew the stand-in.
inline constexpr Vitals::Flag sStandIn{ .mName = "stand-in", .mWeight = Vitals::Weight::Cost };

/// A shown texture stood coarser than it wants for more than `FrameJudge::sBelowWantFramesMost` frames on end.
inline constexpr Vitals::Flag sBelowWant{ .mName = "below-want", .mWeight = Vitals::Weight::Cost };

/// What the residency's plan could fit nowhere at its floor.
inline constexpr Vitals::Flag sStarved{ .mName = "starved", .mWeight = Vitals::Weight::Cost };

/// The content gave something the renderer could not use, which `Rtx::Refusals` logs.
inline constexpr Vitals::Flag sRefused{
    .mName = "refused",
    .mWeight = Vitals::Weight::Fault,
    .mSaid = Vitals::Said::Already,
};

/// The frame's thread waited over a millisecond for another of the game's threads.
inline constexpr Vitals::Flag sFrameWaited{ .mName = "frame-waited" };

/// It was ready for over a millisecond with no CPU free.
inline constexpr Vitals::Flag sFrameCrowded{ .mName = "frame-crowded" };

/// It stood still for over a millisecond, and nothing says why.
inline constexpr Vitals::Flag sFrameUnnamed{ .mName = "frame-unnamed" };

/// It asked something of the disk.
inline constexpr Vitals::Flag sFrameDisk{ .mName = "frame-disk" };

/// A thread started while the game was being played.
inline constexpr Vitals::Flag sThreadInPlay{ .mName = "thread-in-play" };

/// How much of a frame is judged.
enum class Judges : std::uint8_t {
    Everything,

    /// Neither its time nor its picture: the world stood paused, or a run does not measure it.
    ContentAlone,
};

/// **The one rule a traced frame is judged by, in the game and in the harness** (`docs/vitals.md`), and where its
/// seconds went. Each run holds one and says what is slow.
class FrameJudge {
public:
    FrameJudge(
        const Threads::ThreadSystem& threads,
        const Disk::FileSystem& disk,
        Vitals::Board& board,
        std::chrono::nanoseconds slow
    );

    /// Every frame the run traced, in order.
    void judge(const FrameReport& report, Judges judges);

    /// How long a frame of a game that somebody plays takes to be slow.
    static constexpr std::chrono::milliseconds sSlowPlayed{ 100 };

    /// How much longer than the frame before a slow frame takes to be a hitch: Unreal's `t.HitchVersusNonHitchRatio`,
    /// so a slow stretch is one hitch and not a hundred.
    static constexpr double sHitchRatio = 1.5;

    /// Two seconds of frames at sixty, past a raise that waits a chunk's room or a want that fell and holds
    /// (`Residency::sWantHold`).
    static constexpr std::uint32_t sBelowWantFramesMost = 120;

private:
    void judgeTime(const FrameReport& report);
    void judgePicture(const FrameReport& report);

    /// How the thread stood still over the frame before, where that was judged whole too.
    void judgeStates(const Common::FrameShare& share);

    /// Takes what was started since the last frame, and raises it where `isPlayed`.
    void judgeThreads(bool isPlayed);
    void judgeContent(std::span<const Rtx::Refusal> met);

    /// What the frames spent in one stretch so far, in seconds, which the board's history holds as a share of each.
    struct Spent {
        Spent(const Rtx::Timing timing, const Vitals::Figure& figure)
            : mTiming(timing)
            , mFigure(figure) {}

        Rtx::Timing mTiming;
        Vitals::Figure mFigure;
        double mSeconds = 0.0;
    };

    const Threads::ThreadSystem& mThreads;
    const Disk::FileSystem& mDisk;
    Vitals::Board& mBoard;
    double mSlowMs;

    Vitals::Figure mFramesFigure;
    std::uint64_t mFrames = 0;
    Vitals::Figure mPagesFigure;
    std::uint64_t mPages = 0;
    std::vector<Spent> mSpent;

    /// The last frame judged for its time, which a hitch stands out from, and the meshes the last frame brought.
    double mLastMs = 0.0;
    std::uint32_t mArrived = 0;

    std::uint32_t mBelowWantRun = 0;

    /// Whether the last frame was judged whole, so what led up to this one is the game's own.
    bool mFollows = false;

    /// How many threads of each kind were started, as of the last frame.
    std::vector<std::uint32_t> mStarted;
    std::vector<Threads::RoleFigures> mRoles;

    /// How many of the scene's refusals, in the order met, are raised so far.
    std::size_t mRefusalsRead = 0;

    /// Refilled for each, so a frame that is slow again grows no string.
    std::string mSubject;
    std::string mNote;
};
} // namespace MWRender
