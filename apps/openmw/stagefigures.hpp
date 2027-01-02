#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

#include <osg/ref_ptr>

#include <components/debug/framestats.hpp>
#include <components/vitals/figure.hpp>

namespace osg {
class Stats;
}

namespace Debug {
class LongestStage;
}

namespace Vitals {
class Board;
}

namespace OMW {
/// **Where the seconds of the game's stages go**: a figure a stage (`UserStatsType`) on the vitals board, which stage
/// the frame's update stood longest in, and the rasterizer's overlay, where that is shown.
class StageFigures final : public Debug::FrameStats {
public:
    StageFigures(Vitals::Board& board, Debug::LongestStage& longest, osg::Stats& overlay);
    ~StageFigures() override;

    /// The stages always: the board stands in every session.
    bool collectStats(const std::string& category) const override;

    /// Each stage from one thread at a time.
    void setAttribute(std::uint32_t frameNumber, const std::string& name, double value) override;

private:
    /// What a stage took so far, which the board's history holds as a share of each second.
    struct Spent {
        Spent(const Vitals::Figure& figure, const char* const ofUpdate)
            : mFigure(figure)
            , mOfUpdate(ofUpdate) {}

        Vitals::Figure mFigure;

        /// The stage's name where it is a part of the frame's update, and null where it runs beside it or after.
        const char* mOfUpdate;
        double mSeconds = 0.0;
    };

    Debug::LongestStage& mLongest;
    osg::ref_ptr<osg::Stats> mOverlay;

    /// By the name the stage's time is reported under.
    std::unordered_map<std::string, Spent> mStages;
};
} // namespace OMW
