#include "navquestions.hpp"

#include <format>

#include <apps/rtxtool/instruments/jsontext.hpp>

#include "navspread.hpp"

namespace RtxTool {
std::string_view nameOf(const NavQuestion question) {
    switch (question) {
        case NavQuestion::Edge:
            return "edge";
        case NavQuestion::Linked:
            return "linked";
        case NavQuestion::Across:
            return "across";
    }
    return {};
}

void NavQuestions::add(const std::string_view walker, const NavQuestion question, const std::chrono::nanoseconds took) {
    mTook[{ std::string(walker), question }].push_back(std::chrono::duration<double, std::micro>(took).count());
}

std::string NavQuestions::describe() const {
    std::string text;
    for (const auto& [asked, took] : mTook) {
        std::vector<double> samples = took;
        const NavSpread spread = NavSpread::of(samples);
        text += std::format(
            "  {:<8} {:<6} {:>7} paths, {:>7.1f} us at the mean, p99 {:>7.1f} us, longest {:>8.1f} us\n", asked.first,
            nameOf(asked.second), spread.mCount, spread.getMean(), spread.mP99, spread.mMost
        );
    }
    return text;
}

std::string NavQuestions::toRecord() const {
    std::string text;
    for (const auto& [asked, took] : mTook) {
        std::vector<double> samples = took;
        text += std::format(
            R"({{"questions": {{"walker": {}, "asked": {}, "us": {}}}}})"
            "\n",
            jsonString(asked.first), jsonString(nameOf(asked.second)), NavSpread::of(samples).toJson()
        );
    }
    return text;
}
} // namespace RtxTool
