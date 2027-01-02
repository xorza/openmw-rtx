#include "framejudge.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/frameshare.hpp>
#include <components/common/vitals/label.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/threads/rolefigures.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>

#include "framereport.hpp"

namespace MWRender {
namespace {
constexpr std::array<std::string_view, Rtx::sRefusedKinds> sRefusedNames{ "a mesh", "a model", "a texture",
    "a sky layer", "a moon", "a lamp", "an emitter", "an emitter's sprites", "a surface's state" };

struct Row {
    Rtx::Timing mTiming;
    Common::Label mName;
};

/// The stretches that close a frame, the share of one of them that the CPU stood still for the card in, and how else
/// the game's thread stood still.
constexpr std::array sRows{
    Row{ Rtx::Timing::Update, "frame: update" },
    Row{ Rtx::Timing::Interface, "frame: interface" },
    Row{ Rtx::Timing::Hidden, "frame: hidden" },
    Row{ Rtx::Timing::Walk, "frame: walk" },
    Row{ Rtx::Timing::Place, "frame: place" },
    Row{ Rtx::Timing::Views, "frame: views" },
    Row{ Rtx::Timing::Trace, "frame: trace" },
    Row{ Rtx::Timing::Present, "frame: present" },
    Row{ Rtx::Timing::Finish, "frame: finish" },
    Row{ Rtx::Timing::Wait, "waited for the card" },
    Row{ Rtx::Timing::Ready, "frame: no CPU free" },
    Row{ Rtx::Timing::Named, "frame: waited" },
    Row{ Rtx::Timing::Unnamed, "frame: stood unnamed" },
    Row{ Rtx::Timing::Files, "frame: at a file" },
};

/// **An eighth of a frame at 120 Hz**: standing still for less explains no slow frame, and is no finding.
constexpr std::chrono::milliseconds sStillMost{ 1 };
constexpr double sWorthSayingMs = Common::millisecondsOf(sStillMost);

/// Why the thread stood still in `share`, each part that is worth saying.
void describeStill(const Common::FrameShare& share, std::string& into) {
    if (const std::optional<Common::Deed>& wait = share.mLongestWait;
        wait.has_value() && Common::millisecondsOf(wait->mTook) >= sWorthSayingMs) {
        std::format_to(
            std::back_inserter(into), "; waited {:.1f} for \"{}\"", Common::millisecondsOf(wait->mTook),
            wait->mLabel.getText()
        );
        if (wait->mBy.has_value() && *wait->mBy != wait->mLabel) {
            std::format_to(
                std::back_inserter(into), ", {} by \"{}\"", wait->mDoing == Common::Doing::Lock ? "held" : "ended",
                wait->mBy->getText()
            );
        }
        if (const double atFile = Common::millisecondsOf(wait->mByInCalls); atFile >= sWorthSayingMs) {
            std::format_to(std::back_inserter(into), ", {:.1f} of it at a file", atFile);
        }
    }
    if (const double atFile = Common::millisecondsOf(share.mInCalls); atFile >= sWorthSayingMs) {
        std::format_to(std::back_inserter(into), "; at the disk for {:.1f}", atFile);
    }
    const double readyMs = Common::millisecondsOf(share.mReady.value_or(std::chrono::nanoseconds::zero()));
    if (readyMs >= sWorthSayingMs) {
        std::format_to(std::back_inserter(into), "; no CPU free for {:.1f}", readyMs);
    }
    if (const double unnamedMs = Common::millisecondsOf(share.unnamed()); unnamedMs >= sWorthSayingMs) {
        std::format_to(std::back_inserter(into), "; stood {:.1f} for no known reason", unnamedMs);
    }
    if (share.mPagesFetched.value_or(0) > 0) {
        std::format_to(std::back_inserter(into), "; {} pages came from the disk", *share.mPagesFetched);
    }
}
} // namespace

FrameJudge::FrameJudge(
    const Threads::ThreadSystem& threads,
    const Disk::FileSystem& disk,
    Vitals::Board& board,
    const std::chrono::nanoseconds slow
)
    : mThreads(threads)
    , mDisk(disk)
    , mBoard(board)
    , mSlowMs(Common::millisecondsOf(slow))
    , mFramesFigure(board.addFigure("frames", Vitals::Unit::Number, Vitals::Kind::Total))
    , mPagesFigure(board.addFigure("frame: pages from the disk", Vitals::Unit::Number, Vitals::Kind::Total)) {
    mSpent.reserve(sRows.size());
    for (const Row& row : sRows) {
        mSpent.emplace_back(row.mTiming, board.addFigure(row.mName, Vitals::Unit::Share, Vitals::Kind::Total));
    }
}

void FrameJudge::judge(const FrameReport& report, const Judges judges) {
    mFramesFigure.set(static_cast<double>(++mFrames));
    if (report.mClosed.has_value()) {
        for (Spent& spent : mSpent) {
            spent.mSeconds += report.mClosed->at(spent.mTiming) / 1000.0;
            spent.mFigure.set(spent.mSeconds);
        }
    }

    mPages += report.mShare.mPagesFetched.value_or(0);
    mPagesFigure.set(static_cast<double>(mPages));

    judgeContent(report.mRefusals);
    const bool isWhole = judges == Judges::Everything;
    const bool isPlayed = std::exchange(mFollows, isWhole) && isWhole;
    judgeThreads(isPlayed);
    if (isPlayed) {
        judgeStates(report.mShare);
    }
    if (isWhole) {
        judgePicture(report);
        judgeTime(report);
    } else {
        // What is judged next follows nothing judged.
        mLastMs = 0.0;
        mBelowWantRun = 0;
    }
    mArrived = report.mUpload.mArrivedMeshes;
}

void FrameJudge::judgeTime(const FrameReport& report) {
    if (!report.mClosed.has_value()) {
        return;
    }
    // What a screen of the interface took is the screen's: a player waits for it knowing why.
    Rtx::FrameSpend spend = report.mClosed->seen();
    spend.at(Rtx::Timing::Frame) -= spend.at(Rtx::Timing::Interface);
    spend.at(Rtx::Timing::Interface) = 0.0;

    const double frameMs = spend.at(Rtx::Timing::Frame);
    const double lastMs = std::exchange(mLastMs, frameMs);
    if (frameMs <= mSlowMs) {
        return;
    }

    // **The span is the frame before's work with the update this one arrived through**, so what arrived on the frame
    // before is named.
    mNote.clear();
    std::format_to(std::back_inserter(mNote), "{:.1f} ms after {:.1f}", frameMs, lastMs);
    if (report.mHeldAtCrossing.has_value()) {
        std::format_to(std::back_inserter(mNote), ", its crossing held {:.1f} ms", report.mHeldAtCrossing->mMs);
    }
    std::format_to(std::back_inserter(mNote), ": {} meshes arrived, {}", mArrived, Rtx::describeStretches(spend));
    if (report.mStage.has_value()) {
        std::format_to(
            std::back_inserter(mNote), "; of the update, {} {:.1f}", report.mStage->mName, report.mStage->mMs
        );
    }
    describeStill(report.mShare, mNote);

    mSubject.clear();
    std::format_to(std::back_inserter(mSubject), "led by {}", Rtx::sTimings.name(Rtx::leadingStretch(spend)));
    const bool isHitch = lastMs > 0.0 && frameMs > sHitchRatio * lastMs;
    mBoard.raise(isHitch ? sHitch : sSlowFrames, { .mSubject = mSubject, .mNote = mNote, .mWorst = frameMs });
}

void FrameJudge::judgeStates(const Common::FrameShare& share) {
    const auto raise
        = [&](const Vitals::Flag& flag, const std::string_view subject, const std::chrono::nanoseconds took) {
              mBoard.raise(flag, { .mSubject = subject, .mNote = mNote, .mWorst = Common::millisecondsOf(took) });
          };
    if (const std::optional<Common::Deed>& wait = share.mLongestForThread;
        wait.has_value() && wait->mTook > sStillMost) {
        mNote.clear();
        if (*wait->mBy != wait->mLabel) {
            std::format_to(std::back_inserter(mNote), "for \"{}\"", wait->mBy->getText());
        }
        raise(sFrameWaited, wait->mLabel.getText(), wait->mTook);
    }
    mNote.clear();
    if (share.mReady.value_or(std::chrono::nanoseconds::zero()) > sStillMost) {
        raise(sFrameCrowded, "", *share.mReady);
    }
    if (share.unnamed() > sStillMost) {
        if (share.mPagesFetched.value_or(0) > 0) {
            std::format_to(std::back_inserter(mNote), "{} pages came from the disk", *share.mPagesFetched);
        }
        raise(sFrameUnnamed, "", share.unnamed());
    }
    if (const std::optional<Common::Deed>& call = share.mLongestCall; call.has_value()) {
        mNote.clear();
        if (call->mSubject.has_value()) {
            mNote = Files::pathToUnicodeString(mDisk.pathOf(static_cast<std::size_t>(*call->mSubject)).filename());
        }
        raise(sFrameDisk, call->mLabel.getText(), share.mInCalls);
    }
}

void FrameJudge::judgeThreads(const bool isPlayed) {
    mThreads.read(mRoles);
    for (std::size_t at = 0; at < mRoles.size(); ++at) {
        const std::uint32_t before = at < mStarted.size() ? mStarted[at] : 0;
        if (isPlayed && mRoles[at].mStarted > before) {
            mBoard.raise(
                sThreadInPlay,
                { .mSubject = mRoles[at].mRole.getText(),
                    .mNote = "",
                    .mWorst = static_cast<double>(mRoles[at].mStarted - before) }
            );
        }
    }
    mStarted.clear();
    for (const Threads::RoleFigures& role : mRoles) {
        mStarted.push_back(role.mStarted);
    }
}

void FrameJudge::judgePicture(const FrameReport& report) {
    const auto raise = [&](const Vitals::Flag& flag, const std::uint32_t worst) {
        mBoard.raise(flag, { .mSubject = "", .mNote = mNote, .mWorst = static_cast<double>(worst) });
    };
    if (const std::uint32_t standIns = report.lack().standIns(); standIns > 0) {
        mNote.clear();
        std::format_to(std::back_inserter(mNote), "{} textures", standIns);
        raise(sStandIn, standIns);
    }

    mBelowWantRun = report.mResidency.mBelowWant > 0 ? mBelowWantRun + 1 : 0;
    if (mBelowWantRun > sBelowWantFramesMost) {
        mNote.clear();
        std::format_to(std::back_inserter(mNote), "for {} frames on end", mBelowWantRun);
        raise(sBelowWant, mBelowWantRun);
    }

    const std::uint32_t textures = report.mResidency.mStarvedTextures;
    const std::uint32_t structures = report.mResidency.mStarvedStructures;
    if (textures + structures > 0) {
        mNote.clear();
        std::format_to(
            std::back_inserter(mNote), "{} textures and {} meshes fitted nowhere at their floors", textures, structures
        );
        raise(sStarved, textures + structures);
    }
}

void FrameJudge::judgeContent(const std::span<const Rtx::Refusal> met) {
    assert(met.size() >= mRefusalsRead && "a scene's record of refusals only grows");
    for (const Rtx::Refusal& refusal : met.subspan(mRefusalsRead)) {
        mSubject = sRefusedNames[static_cast<std::size_t>(refusal.mKind)];
        if (!refusal.mName.empty()) {
            std::format_to(std::back_inserter(mSubject), " \"{}\"", refusal.mName);
        }
        std::format_to(std::back_inserter(mSubject), ": {}", refusal.mWhy);
        mBoard.raise(sRefused, { .mSubject = mSubject });
    }
    mRefusalsRead = met.size();
}
} // namespace MWRender
