#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace RtxTool {
/// What a path was asked between.
enum class NavQuestion : std::uint8_t {
    /// The two nodes of an edge of a pathgrid, which is short.
    Edge,

    /// Those of an edge with no way, asked again over the pathgrid's own links.
    Linked,

    /// The two of a cell's nodes that lie furthest apart and that a creature still travels between.
    Across,
};

std::string_view nameOf(NavQuestion question);

/// How long the navigator took over each path it was asked for, by the walker and by what was asked.
class NavQuestions {
public:
    void add(std::string_view walker, NavQuestion question, std::chrono::nanoseconds took);

    bool isEmpty() const { return mTook.empty(); }

    /// A line a walker and question: how many, and the microseconds of the mean, the p99 and the longest.
    std::string describe() const;

    /// The record's lines, a `{"questions": …}` each.
    std::string toRecord() const;

private:
    /// In microseconds.
    std::map<std::pair<std::string, NavQuestion>, std::vector<double>, std::less<>> mTook;
};
} // namespace RtxTool
