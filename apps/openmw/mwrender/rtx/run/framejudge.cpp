#include "framejudge.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/label.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/scene/refusal.hpp>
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

/// The stretches that close a frame, and the share of one of them that the CPU stood still for the card in.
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
};
} // namespace

FrameJudge::FrameJudge(Vitals::Board& board, const std::chrono::nanoseconds slow)
    : mBoard(board)
    , mSlowMs(Common::millisecondsOf(slow))
    , mFramesFigure(board.addFigure("frames", Vitals::Unit::Number, Vitals::Kind::Total)) {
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

    judgeContent(report.mRefusals);
    if (judges == Judges::Everything) {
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

    mSubject.clear();
    std::format_to(std::back_inserter(mSubject), "led by {}", Rtx::sTimings.name(Rtx::leadingStretch(spend)));
    const bool isHitch = lastMs > 0.0 && frameMs > sHitchRatio * lastMs;
    mBoard.raise(isHitch ? sHitch : sSlowFrames, { .mSubject = mSubject, .mNote = mNote, .mWorst = frameMs });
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
