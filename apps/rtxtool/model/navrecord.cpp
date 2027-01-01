#include "navrecord.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include <components/common/math/math.hpp>

#include "blockfile.hpp"

namespace RtxTool {
namespace {
/// How much longer than its edge a way may be, whichever of the two allows more: a node stands off the ground its
/// walker takes, and a short edge past a post is walked round it.
constexpr float sDirectTimes = 2.0f;
constexpr float sDirectSlack = 256.0f;

bool holds(const std::vector<GridEdge>& edges, const GridEdge& edge) {
    return std::ranges::binary_search(edges, edge);
}

std::string listed(const std::vector<GridEdge>& edges) {
    std::string text;
    for (const GridEdge& edge : edges) {
        text += std::format("{}{}-{}", text.empty() ? "" : ", ", edge.mFrom, edge.mTo);
    }
    return text;
}

std::optional<GridEdge> parseEdge(const std::string_view text) {
    GridEdge edge;
    const std::size_t dash = text.find('-');
    if (dash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto read = [](const std::string_view number, auto& into) {
        const char* const end = std::to_address(number.end());
        const auto [last, failed] = std::from_chars(std::to_address(number.begin()), end, into);
        return failed == std::errc() && last == end;
    };
    const bool whole = read(text.substr(0, dash), edge.mFrom) && read(text.substr(dash + 1), edge.mTo);
    return whole ? std::optional(edge) : std::nullopt;
}

std::vector<GridEdge> readList(const BlockFile& file, const BlockField& field) {
    std::vector<GridEdge> edges;
    for (const std::string& name : splitNames(field.mValue)) {
        const std::optional<GridEdge> edge = parseEdge(name);
        if (!edge.has_value()) {
            file.refuseValue(field, "is not a list of edges");
        }
        edges.push_back(*edge);
    }
    std::ranges::sort(edges);
    return edges;
}

/// The answers by their cell and walker.
using Known = std::map<std::pair<std::string_view, std::string_view>, const EdgesAsked*>;

Known byPlace(const std::span<const EdgesAsked> asked) {
    Known known;
    for (const EdgesAsked& place : asked) {
        known[{ place.mCell, place.mWalker }] = &place;
    }
    return known;
}

/// Why an edge is noted.
struct Whys {
    std::string_view mLost;
    std::string_view mRound;
    std::string_view mLinkedLost;
    std::string_view mLinkedRound;
};

/// The edges of `one` that answer worse than in `other`.
std::vector<EdgeNoted> findFallen(
    const std::span<const EdgesAsked> one,
    const std::span<const EdgesAsked> other,
    const Whys& whys
) {
    const Known known = byPlace(other);
    std::vector<EdgeNoted> fallen;
    for (const EdgesAsked& place : one) {
        const auto found = known.find({ place.mCell, place.mWalker });
        if (found == known.end()) {
            continue;
        }
        const EdgesAsked& was = *found->second;
        const auto note = [&](const GridEdge& edge, const std::string_view why) {
            fallen.push_back(EdgeNoted{ place.mCell, place.mWalker, edge, std::string(why) });
        };
        for (const GridEdge& edge : place.mGround.mLost) {
            if (!holds(was.mGround.mLost, edge)) {
                note(edge, whys.mLost);
            }
        }
        for (const GridEdge& edge : place.mGround.mRound) {
            if (!holds(was.mGround.mLost, edge) && !holds(was.mGround.mRound, edge)) {
                note(edge, whys.mRound);
            }
        }
        if (!place.mLinked.has_value() || !was.mLinked.has_value()) {
            continue;
        }
        // One that had a way over the ground is noted by that already.
        for (const GridEdge& edge : place.mLinked->mLost) {
            if (holds(was.mGround.mLost, edge) && !holds(was.mLinked->mLost, edge)) {
                note(edge, whys.mLinkedLost);
            }
        }
        for (const GridEdge& edge : place.mLinked->mRound) {
            if (holds(was.mGround.mLost, edge) && !holds(was.mLinked->mLost, edge)
                && !holds(was.mLinked->mRound, edge)) {
                note(edge, whys.mLinkedRound);
            }
        }
    }
    return fallen;
}
} // namespace

bool isDirect(const float way, const float edge) {
    return way <= std::max(edge * sDirectTimes, edge + sDirectSlack);
}

std::vector<EdgeNoted> findWorse(const std::span<const EdgesAsked> now, const std::span<const EdgesAsked> before) {
    return findFallen(
        now, before,
        { .mLost = "had a way",
            .mRound = "had a direct way",
            .mLinkedLost = "had a way over links",
            .mLinkedRound = "had a direct way over links" }
    );
}

std::vector<EdgeNoted> findBetter(const std::span<const EdgesAsked> now, const std::span<const EdgesAsked> before) {
    return findFallen(
        before, now,
        { .mLost = "has a way now",
            .mRound = "has a direct way now",
            .mLinkedLost = "has a way over links now",
            .mLinkedRound = "has a direct way over links now" }
    );
}

std::vector<EdgeNoted> findCrossed(const std::span<const EdgesAsked> asked) {
    std::map<std::string_view, std::vector<const EdgesAsked*>> cells;
    for (const EdgesAsked& place : asked) {
        cells[place.mCell].push_back(&place);
    }

    std::vector<EdgeNoted> crossed;
    for (const auto& [cell, places] : cells) {
        for (const EdgesAsked* const small : places) {
            for (const EdgesAsked* const large : places) {
                const glm::vec3 more = large->mHalfExtents - small->mHalfExtents;
                if (small == large || more.x < 0.0f || more.y < 0.0f || more.z < 0.0f
                    || Common::length2(more) == 0.0f) {
                    continue;
                }
                for (const GridEdge& edge : small->mGround.mLost) {
                    if (!holds(large->mGround.mLost, edge)) {
                        crossed.push_back(EdgeNoted{ small->mCell, small->mWalker, edge, "open to " + large->mWalker });
                    }
                }
            }
        }
    }
    return crossed;
}

std::string describeEdges(const std::span<const EdgesAsked> asked) {
    std::string text;
    for (const EdgesAsked& place : asked) {
        text += std::format(
            "[{}]\nwalker = {}\nhalf = {}, {}, {}\nasked = {}\n", place.mCell, place.mWalker, place.mHalfExtents.x,
            place.mHalfExtents.y, place.mHalfExtents.z, place.mAsked
        );
        const auto list = [&](const std::string_view name, const std::vector<GridEdge>& edges) {
            if (!edges.empty()) {
                text += std::format("{} = {}\n", name, listed(edges));
            }
        };
        list("lost", place.mGround.mLost);
        list("round", place.mGround.mRound);
        if (place.mLinked.has_value()) {
            text += std::format("asked over links = {}\n", place.mGround.mLost.size());
            list("lost over links", place.mLinked->mLost);
            list("round over links", place.mLinked->mRound);
        }
    }
    return text;
}

std::vector<EdgesAsked> readEdges(const BlockFile& file) {
    std::vector<EdgesAsked> asked;
    for (const Block& block : file.getBlocks()) {
        EdgesAsked place{ .mCell = block.mName, .mWalker = {}, .mHalfExtents = {} };
        for (const BlockField& field : block.mFields) {
            if (field.mName == "walker") {
                place.mWalker = field.mValue;
            } else if (field.mName == "half") {
                place.mHalfExtents = file.point(field).narrowed();
            } else if (field.mName == "asked") {
                const float count = file.notNegative(field, "a count");
                place.mAsked = static_cast<std::uint32_t>(count);
            } else if (field.mName == "lost") {
                place.mGround.mLost = readList(file, field);
            } else if (field.mName == "round") {
                place.mGround.mRound = readList(file, field);
            } else if (field.mName == "asked over links") {
                place.mLinked.emplace();
            } else if (place.mLinked.has_value() && field.mName == "lost over links") {
                place.mLinked->mLost = readList(file, field);
            } else if (place.mLinked.has_value() && field.mName == "round over links") {
                place.mLinked->mRound = readList(file, field);
            } else {
                file.refuseUnknown(field, "record of edges");
            }
        }
        if (place.mWalker.empty()) {
            file.refuse(block.mLine, "the record of \"" + block.mName + "\" names no walker");
        }
        asked.push_back(std::move(place));
    }
    return asked;
}

std::string describeNoted(const std::span<const EdgeNoted> edges) {
    std::string text;
    for (const EdgeNoted& worse : edges) {
        text += std::format(
            "[{}]\nwalker = {}\nedge = {}-{}\nwhy = {}\n", worse.mCell, worse.mWalker, worse.mEdge.mFrom,
            worse.mEdge.mTo, worse.mWhy
        );
    }
    return text;
}

std::vector<EdgeNoted> readNoted(const BlockFile& file) {
    std::vector<EdgeNoted> edges;
    for (const Block& block : file.getBlocks()) {
        EdgeNoted worse{ .mCell = block.mName, .mWalker = {}, .mEdge = {}, .mWhy = {} };
        bool isNamed = false;
        for (const BlockField& field : block.mFields) {
            if (field.mName == "walker") {
                worse.mWalker = field.mValue;
            } else if (field.mName == "edge") {
                const std::optional<GridEdge> edge = parseEdge(field.mValue);
                if (!edge.has_value()) {
                    file.refuseValue(field, "is no edge");
                }
                worse.mEdge = *edge;
                isNamed = true;
            } else if (field.mName == "why") {
                worse.mWhy = field.mValue;
            } else {
                file.refuseUnknown(field, "record of worse edges");
            }
        }
        if (!isNamed || worse.mWalker.empty()) {
            file.refuse(block.mLine, "the record of \"" + block.mName + "\" names no walker's edge");
        }
        edges.push_back(std::move(worse));
    }
    return edges;
}

EdgesRecord joinEdges(std::vector<EdgesRecord> parts) {
    EdgesRecord whole;
    for (EdgesRecord& part : parts) {
        std::ranges::move(part.mEdges, std::back_inserter(whole.mEdges));
        std::ranges::move(part.mCrossed, std::back_inserter(whole.mCrossed));
    }
    // Stable, since a cell is asked whole by one part, its sizes in order.
    std::ranges::stable_sort(whole.mEdges, {}, &EdgesAsked::mCell);
    std::ranges::stable_sort(whole.mCrossed, {}, &EdgeNoted::mCell);
    return whole;
}

std::string summarizeEdges(const std::span<const EdgesAsked> asked) {
    struct Sum {
        std::uint64_t mPlaces = 0;
        std::uint64_t mAsked = 0;
        std::uint64_t mLost = 0;
        std::uint64_t mRound = 0;

        /// None where a place was asked without the links.
        std::optional<std::uint64_t> mLinkedLost = 0;
    };

    std::map<std::string_view, Sum> sums;
    for (const EdgesAsked& place : asked) {
        Sum& sum = sums[place.mWalker];
        ++sum.mPlaces;
        sum.mAsked += place.mAsked;
        sum.mLost += place.mGround.mLost.size();
        sum.mRound += place.mGround.mRound.size();
        if (!place.mLinked.has_value()) {
            sum.mLinkedLost.reset();
        } else if (sum.mLinkedLost.has_value()) {
            *sum.mLinkedLost += place.mLinked->mLost.size();
        }
    }

    std::string text;
    for (const auto& [walker, sum] : sums) {
        text += std::format(
            "  {:<8} {:>7} edges in {:>4} places, {:>5} with no way ({:.2f}%), {:>5} led round ({:.2f}%)", walker,
            sum.mAsked, sum.mPlaces, sum.mLost,
            100.0 * static_cast<double>(sum.mLost) / static_cast<double>(std::max<std::uint64_t>(sum.mAsked, 1)),
            sum.mRound,
            100.0 * static_cast<double>(sum.mRound) / static_cast<double>(std::max<std::uint64_t>(sum.mAsked, 1))
        );
        if (sum.mLinkedLost.has_value()) {
            text += std::format(", {:>5} with none over links either", *sum.mLinkedLost);
        }
        text += '\n';
    }
    return text;
}

std::string describeWalks(const std::span<const WalkMet> met) {
    std::string text;
    for (const WalkMet& walk : met) {
        text += std::format(
            "[{}]\nend = {}\nseconds = {}\norigin = {}\n", walk.mName, nameOf(walk.mEnd), walk.mSeconds, walk.mOrigin
        );
    }
    return text;
}

std::vector<WalkMet> readWalksMet(const BlockFile& file) {
    std::vector<WalkMet> met;
    for (const Block& block : file.getBlocks()) {
        WalkMet walk{ .mName = block.mName, .mOrigin = {} };
        for (const BlockField& field : block.mFields) {
            if (field.mName == "end") {
                const std::optional<WalkEnd> end = walkEndNamed(field.mValue);
                if (!end.has_value()) {
                    file.refuseValue(field, "is no end of a walk");
                }
                walk.mEnd = *end;
            } else if (field.mName == "seconds") {
                walk.mSeconds = file.notNegative(field, "a length of time");
            } else if (field.mName == "origin") {
                walk.mOrigin = field.mValue;
            } else {
                file.refuseUnknown(field, "record of walks");
            }
        }
        met.push_back(std::move(walk));
    }
    return met;
}

std::vector<std::string> findWorse(const std::span<const WalkMet> now, const std::span<const WalkMet> before) {
    std::vector<std::string> worse;
    for (const WalkMet& walk : now) {
        const auto was = std::ranges::find(before, walk.mName, &WalkMet::mName);
        if (was != before.end() && was->mEnd == WalkEnd::Arrived && walk.mEnd != WalkEnd::Arrived) {
            worse.push_back(
                std::format("{}: {} after {:.1f} s, and arrived before", walk.mName, nameOf(walk.mEnd), walk.mSeconds)
            );
        }
    }
    return worse;
}

std::vector<std::string> findBetter(const std::span<const WalkMet> now, const std::span<const WalkMet> before) {
    std::vector<std::string> better;
    for (const WalkMet& walk : now) {
        const auto was = std::ranges::find(before, walk.mName, &WalkMet::mName);
        if (was != before.end() && was->mEnd != WalkEnd::Arrived && walk.mEnd == WalkEnd::Arrived) {
            better.push_back(
                std::format("{}: arrived after {:.1f} s, and {} before", walk.mName, walk.mSeconds, nameOf(was->mEnd))
            );
        }
    }
    return better;
}

std::string summarizeWalks(const std::span<const WalkMet> met) {
    return std::format(
        "{} of {} legs arrived\n", std::ranges::count(met, WalkEnd::Arrived, &WalkMet::mEnd), met.size()
    );
}
} // namespace RtxTool
