#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace RtxTool {
/// What many of one thing came to: how many, their sum, and by nearest rank, as `summarise` takes a rank, the middle
/// one and the one that one in a hundred is over. All nought for none.
struct NavSpread {
    std::uint64_t mCount = 0;
    double mSum = 0.0;
    double mMedian = 0.0;
    double mP99 = 0.0;
    double mMost = 0.0;

    double getMean() const { return mCount == 0 ? 0.0 : mSum / static_cast<double>(mCount); }

    /// Sorts `samples`.
    static NavSpread of(std::vector<double>& samples);

    /// As an object of the record.
    std::string toJson() const;
};
} // namespace RtxTool
