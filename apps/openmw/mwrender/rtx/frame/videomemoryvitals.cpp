#include "videomemoryvitals.hpp"

#include <chrono>

#include <components/rtx/renderer/memoryreport.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/limit.hpp>

namespace MWRender {
VideoMemoryVitals::VideoMemoryVitals(Vitals::Board& board)
    : mHeld(board.addFigure("video memory", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mBudget(board.addFigure("video memory budget", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mContent(board.addFigure("video memory of the content", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mOver(board.addFigure("video memory over budget", Vitals::Unit::Bytes, Vitals::Kind::Level)) {
    board.addLimit(
        {
            .mFigure = mOver,
            .mSide = Vitals::Limit::Side::Over,
            .mBound = 0.0,
            .mFor = std::chrono::seconds(5),
            .mFlag = &sVideoOverBudget,
        }
    );
}

void VideoMemoryVitals::tell(const Rtx::MemoryReport& memory) const {
    mContent.set(static_cast<double>(memory.mUses.mContent));
    const Rtx::HeapUse& video = memory.mHeaps.at(memory.mVideoHeap);
    if (video.mBudget == 0) {
        return;
    }
    mHeld.set(static_cast<double>(video.mHeld));
    mBudget.set(static_cast<double>(video.mBudget));
    mOver.set(video.mHeld > video.mBudget ? static_cast<double>(video.mHeld - video.mBudget) : 0.0);
}
} // namespace MWRender
