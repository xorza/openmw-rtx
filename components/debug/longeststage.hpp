#pragma once

#include <optional>
#include <string_view>
#include <utility>

namespace Debug {
/// One stage of the game's update and how long it took.
struct Stage {
    /// A literal's.
    std::string_view mName;
    double mMs = 0.0;
};

/// **Which stage of the game's update took longest since it was last asked**: what a slow frame's update is named by.
/// The frame's own thread.
class LongestStage {
public:
    void offer(const Stage& stage) {
        if (!mLongest.has_value() || stage.mMs > mLongest->mMs) {
            mLongest = stage;
        }
    }

    std::optional<Stage> take() { return std::exchange(mLongest, std::nullopt); }

private:
    std::optional<Stage> mLongest;
};
} // namespace Debug
