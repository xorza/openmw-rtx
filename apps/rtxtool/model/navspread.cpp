#include "navspread.hpp"

#include <format>
#include <numeric>

#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/jsontext.hpp>

namespace RtxTool {
NavSpread NavSpread::of(std::vector<double>& samples) {
    if (samples.empty()) {
        return {};
    }
    const FrameTimes ranks = summarise(samples);
    return { .mCount = samples.size(),
        .mSum = std::accumulate(samples.begin(), samples.end(), 0.0),
        .mMedian = ranks.mMedian,
        .mP99 = ranks.mP99,
        .mMost = ranks.mWorst };
}

std::string NavSpread::toJson() const {
    return std::format(
        R"({{"count": {}, "sum": {}, "median": {}, "p99": {}, "most": {}}})", mCount, jsonNumber(mSum, 3),
        jsonNumber(mMedian, 3), jsonNumber(mP99, 3), jsonNumber(mMost, 3)
    );
}
} // namespace RtxTool
