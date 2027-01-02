#include "stagefigures.hpp"

#include <array>
#include <cstdint>
#include <string>

#include <osg/Stats>

#include <components/common/vitals/label.hpp>
#include <components/debug/longeststage.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>

#include "profile.hpp"

namespace OMW {
namespace {
struct Row {
    const UserStats* mStats;
    Common::Label mFigure;
    const char* mOfUpdate;
};

const std::string sStagesCategory = "engine";
} // namespace

StageFigures::StageFigures(Vitals::Board& board, Debug::LongestStage& longest, osg::Stats& overlay)
    : mLongest(longest)
    , mOverlay(&overlay) {
    const std::array rows{
        Row{ &UserStatsValue<UserStatsType::Input>::sValue, "stage: input", "input" },
        Row{ &UserStatsValue<UserStatsType::Sound>::sValue, "stage: sound", "sound" },
        Row{ &UserStatsValue<UserStatsType::LuaSyncUpdate>::sValue, "stage: Lua's changes", "Lua's changes" },
        Row{ &UserStatsValue<UserStatsType::State>::sValue, "stage: state", "state" },
        Row{ &UserStatsValue<UserStatsType::Script>::sValue, "stage: scripts", "scripts" },
        Row{ &UserStatsValue<UserStatsType::Mechanics>::sValue, "stage: mechanics", "mechanics" },
        Row{ &UserStatsValue<UserStatsType::Physics>::sValue, "stage: physics", "physics" },
        Row{ &UserStatsValue<UserStatsType::World>::sValue, "stage: world", "world" },
        Row{ &UserStatsValue<UserStatsType::Gui>::sValue, "stage: windows", "windows" },
        Row{ &UserStatsValue<UserStatsType::Focus>::sValue, "stage: focus", "focus" },
        Row{ &UserStatsValue<UserStatsType::PhysicsWorker>::sValue, "stage: physics beside", nullptr },
        Row{ &UserStatsValue<UserStatsType::Lua>::sValue, "stage: Lua", nullptr },
    };
    static_assert(rows.size() == static_cast<std::size_t>(UserStatsType::Number), "a stage has no figure");
    for (const Row& row : rows) {
        mStages.try_emplace(
            row.mStats->mTaken, board.addFigure(row.mFigure, Vitals::Unit::Share, Vitals::Kind::Total), row.mOfUpdate
        );
    }
}

StageFigures::~StageFigures() = default;

bool StageFigures::collectStats(const std::string& category) const {
    return category == sStagesCategory || mOverlay->collectStats(category);
}

void StageFigures::setAttribute(const std::uint32_t frameNumber, const std::string& name, const double value) {
    if (const auto stage = mStages.find(name); stage != mStages.end()) {
        Spent& spent = stage->second;
        spent.mSeconds += value;
        spent.mFigure.set(spent.mSeconds);
        if (spent.mOfUpdate != nullptr) {
            mLongest.offer({ .mName = spent.mOfUpdate, .mMs = value * 1000.0 });
        }
    }
    // What the overlay is not shown for, it does not keep.
    if (mOverlay->collectStats(sStagesCategory) || mOverlay->collectStats("resource")) {
        mOverlay->setAttribute(frameNumber, name, value);
    }
}
} // namespace OMW
