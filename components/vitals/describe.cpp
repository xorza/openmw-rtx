#include "describe.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "block.hpp"
#include "figure.hpp"

namespace Vitals {
namespace {
constexpr std::chrono::nanoseconds sWordsReach = std::chrono::minutes(1);

/// A sign is why a frame was slow where it was met shortly before it; what a limit judges is met again each second.
constexpr std::chrono::nanoseconds sSignsReach = std::chrono::seconds(10);

/// How much is told at most, as the words go into an issue's address too.
constexpr std::size_t sFiguresTold = 8;
constexpr std::size_t sFlagsTold = 12;

/// How much of its larger end memory no limit judges has to have moved by to be told.
constexpr double sMovedLeast = 0.1;

/// Three digits, so no small value reads as none, and every digit before the point.
std::string digits(const double value) {
    return std::abs(value) >= 100.0 ? std::format("{:.0f}", value) : std::format("{:.3g}", value);
}

std::string bytes(const double value) {
    constexpr double kibibyte = 1024.0;
    const double size = std::abs(value);
    if (size >= kibibyte * kibibyte * kibibyte) {
        return digits(value / (kibibyte * kibibyte * kibibyte)) + " GiB";
    }
    if (size >= kibibyte * kibibyte) {
        return digits(value / (kibibyte * kibibyte)) + " MiB";
    }
    return digits(value / kibibyte) + " KiB";
}

/// The rows of `history` that are whole, the oldest first.
std::vector<const Moment*> rowsOf(const History& history) {
    std::vector<const Moment*> rows;
    const std::size_t count = std::min<std::size_t>(history.mKept, sMomentsKept);
    for (std::size_t at = history.mKept - count; at < history.mKept; ++at) {
        const Moment& row = history.mMoments[at % sMomentsKept];
        if (row.mSequence % 2 == 0) {
            rows.push_back(&row);
        }
    }
    return rows;
}

double valueAt(const Moment& row, const std::size_t figure) {
    return figure < row.mFigures ? static_cast<double>(row.mValues[figure]) : std::nan("");
}

/// Where a figure stood a minute ago, or at its first value since, and where it stands.
struct Moved {
    std::size_t mFigure;
    double mFrom;
    double mTo;

    double share() const {
        const double most = std::max(std::abs(mFrom), std::abs(mTo));
        return most > 0.0 ? std::abs(mTo - mFrom) / most : 0.0;
    }
};

std::string describeFigures(const Block& block, const std::vector<const Moment*>& rows) {
    std::vector<Moved> told;
    for (std::size_t at = 0; at < block.mFigureCount; ++at) {
        const auto said = [&](const Moment* const row) { return !std::isnan(valueAt(*row, at)); };
        const auto first = std::ranges::find_if(rows, said);
        if (first == rows.end() || !said(rows.back())) {
            continue;
        }
        const Moved moved{ .mFigure = at, .mFrom = valueAt(**first, at), .mTo = valueAt(*rows.back(), at) };
        const bool isNought = moved.mFrom == 0.0 && moved.mTo == 0.0;
        const FigureRow& figure = block.mFigures[at];
        // Memory alone unasked, as a time or a count that moved by a tenth says nothing.
        const bool grew = figure.mUnit == Unit::Bytes && figure.mKind == Kind::Level && moved.share() > sMovedLeast;
        if (!isNought && (figure.mJudged || grew)) {
            told.push_back(moved);
        }
    }
    std::ranges::stable_sort(told, [&](const Moved& left, const Moved& right) {
        const bool leftJudged = block.mFigures[left.mFigure].mJudged;
        const bool rightJudged = block.mFigures[right.mFigure].mJudged;
        return leftJudged != rightJudged ? leftJudged : left.share() > right.share();
    });

    std::string line;
    for (const Moved& moved : told | std::views::take(sFiguresTold)) {
        const FigureRow& figure = block.mFigures[moved.mFigure];
        const std::string from = describeValue(moved.mFrom, figure.mUnit, figure.mKind);
        const std::string to = describeValue(moved.mTo, figure.mUnit, figure.mKind);
        line += std::format("{}{} {}", line.empty() ? "In the last minute: " : ", ", figure.mName, from);
        if (from != to) {
            line += " to " + to;
        }
    }
    return line;
}

/// The latest incident of each flag, which is the one its words are about, of those `counts` takes: the gravest first,
/// and the latest of one weight.
template <class Counts>
std::vector<const IncidentRow*> latestOfEachFlag(const Block& block, const Counts& counts) {
    std::vector<const IncidentRow*> latest(block.mFlagCount, nullptr);
    for (std::size_t at = 0; at < block.mIncidentCount; ++at) {
        const IncidentRow& row = block.mIncidents[at];
        if (row.mSequence % 2 == 0 && row.mTimes > 0 && row.mFlag < latest.size() && counts(row)
            && (latest[row.mFlag] == nullptr || row.mLast > latest[row.mFlag]->mLast)) {
            latest[row.mFlag] = &row;
        }
    }
    std::erase(latest, nullptr);
    std::ranges::stable_sort(latest, [&](const IncidentRow* const left, const IncidentRow* const right) {
        const Weight leftWeight = block.mFlags[left->mFlag].mWeight;
        const Weight rightWeight = block.mFlags[right->mFlag].mWeight;
        return leftWeight != rightWeight ? leftWeight < rightWeight : left->mLast > right->mLast;
    });
    return latest;
}

/// `memory-low, 3 times, last "memory available" (310 MiB)`, and `hitch, 3 times` where it names nothing. The note is
/// the worst one's.
std::string describeFlag(const Block& block, const IncidentRow& row) {
    const FlagRow& flag = block.mFlags[row.mFlag];
    std::string text = flag.mName;
    const bool named = row.mSubject[0] != '\0';
    const bool noted = row.mNote[0] != '\0';
    if (flag.mTimes > 1) {
        text += std::format(", {} times{}", flag.mTimes, named || noted ? ", last" : "");
    }
    if (named) {
        text += std::format(" \"{}\"", row.mSubject);
    }
    if (noted) {
        text += std::format(" ({})", row.mNote);
    }
    return text;
}

std::string describeFlags(const Block& block, const std::int64_t end) {
    const std::vector<const IncidentRow*> latest = latestOfEachFlag(block, [&](const IncidentRow& row) {
        return end - row.mLast <= std::chrono::nanoseconds(sMomentsKept * std::chrono::seconds(1)).count();
    });

    std::string line;
    for (const IncidentRow* const row : latest | std::views::take(sFlagsTold)) {
        const auto before = std::chrono::round<std::chrono::seconds>(std::chrono::nanoseconds(end - row->mLast));
        line += std::format(
            "{}{} {} s before the end", line.empty() ? "Flagged: " : "; ", describeFlag(block, *row), before.count()
        );
    }
    if (latest.size() > sFlagsTold) {
        line += std::format("; and {} flags more", latest.size() - sFlagsTold);
    }
    return line;
}

/// When the block was last written to, which is the end a reader finds it at.
std::int64_t endOf(const Block& block, const std::vector<const Moment*>& seconds) {
    std::int64_t end = seconds.empty() ? 0 : seconds.back()->mAt;
    for (std::size_t at = 0; at < block.mIncidentCount; ++at) {
        if (block.mIncidents[at].mSequence % 2 == 0) {
            end = std::max(end, block.mIncidents[at].mLast);
        }
    }
    return end;
}
} // namespace

std::string describeValue(const double value, const Unit unit, const Kind kind) {
    std::string text;
    switch (unit) {
        case Unit::Number:
            text = digits(value);
            break;
        case Unit::Bytes:
            text = bytes(value);
            break;
        case Unit::Milliseconds:
            text = digits(value) + " ms";
            break;
        case Unit::Share:
            return digits(value * 100.0) + "%";
    }
    return kind == Kind::Total ? text + "/s" : text;
}

void describe(const Block& block, std::vector<std::string>& into) {
    into.clear();
    std::vector<const Moment*> seconds = rowsOf(block.mSeconds);
    const std::int64_t end = endOf(block, seconds);
    std::erase_if(seconds, [&](const Moment* const row) { return end - row->mAt > sWordsReach.count(); });

    for (std::string line : { describeFigures(block, seconds), describeFlags(block, end) }) {
        if (!line.empty()) {
            into.push_back(std::move(line));
        }
    }
}

std::string describeSigns(const Block& block, const std::chrono::steady_clock::time_point end) {
    const std::int64_t endAt = std::chrono::nanoseconds(end.time_since_epoch()).count();
    const std::vector<const IncidentRow*> signs = latestOfEachFlag(block, [&](const IncidentRow& row) {
        return block.mFlags[row.mFlag].mWeight == Weight::Sign && endAt - row.mLast <= sSignsReach.count();
    });
    std::string line;
    for (const IncidentRow* const row : signs | std::views::take(sFlagsTold)) {
        line += (line.empty() ? "" : "; ") + describeFlag(block, *row);
    }
    return line;
}

std::string describeCounts(const Block& block) {
    const auto flags = std::span(block.mFlags).first(block.mFlagCount);
    if (std::ranges::none_of(flags, [](const FlagRow& flag) {
            return flag.mTimes > 0 && flag.mWeight != Weight::Sign;
        })) {
        return {};
    }
    std::string line;
    for (const IncidentRow* const row : latestOfEachFlag(block, [](const IncidentRow&) { return true; })) {
        line += (line.empty() ? "" : "; ") + describeFlag(block, *row);
    }
    return line;
}

std::string describeGrowth(const Block& block, const Moment& early) {
    const Moment& now = newestOf(block.mSeconds);
    std::vector<Moved> grown;
    for (std::size_t at = 0; at < block.mFigureCount; ++at) {
        const FigureRow& figure = block.mFigures[at];
        const Moved moved{ .mFigure = at, .mFrom = valueAt(early, at), .mTo = valueAt(now, at) };
        const bool isHeld
            = figure.mKind == Kind::Level && (figure.mUnit == Unit::Bytes || figure.mUnit == Unit::Number);
        if (isHeld && moved.mTo > moved.mFrom && moved.share() > sMovedLeast) {
            grown.push_back(moved);
        }
    }
    std::ranges::stable_sort(grown, std::ranges::greater{}, &Moved::share);

    std::string line;
    for (const Moved& moved : grown | std::views::take(sFiguresTold)) {
        const FigureRow& figure = block.mFigures[moved.mFigure];
        line += std::format(
            "{}{} {} to {}", line.empty() ? "" : ", ", figure.mName,
            describeValue(moved.mFrom, figure.mUnit, figure.mKind), describeValue(moved.mTo, figure.mUnit, figure.mKind)
        );
    }
    return line;
}

void describeHistory(const Block& block, std::string& into) {
    into = "seconds before the end";
    for (std::size_t at = 0; at < block.mFigureCount; ++at) {
        const FigureRow& figure = block.mFigures[at];
        into += '\t';
        into += figure.mName;
        switch (figure.mUnit) {
            case Unit::Number:
                break;
            case Unit::Bytes:
                into += ", bytes";
                break;
            case Unit::Milliseconds:
                into += ", ms";
                break;
            case Unit::Share:
                into += ", share";
                break;
        }
        if (figure.mKind == Kind::Total && figure.mUnit != Unit::Share) {
            into += " a second";
        }
    }
    into += '\n';

    const std::vector<const Moment*> seconds = rowsOf(block.mSeconds);
    const std::int64_t end = endOf(block, seconds);
    std::vector<const Moment*> rows = rowsOf(block.mMinutes);
    if (!seconds.empty()) {
        std::erase_if(rows, [&](const Moment* const minute) { return minute->mAt >= seconds.front()->mAt; });
    }
    rows.insert(rows.end(), seconds.begin(), seconds.end());
    for (const Moment* const row : rows) {
        const double before = std::chrono::duration<double>(std::chrono::nanoseconds(end - row->mAt)).count();
        std::format_to(std::back_inserter(into), "{:.1f}", before);
        for (std::size_t at = 0; at < block.mFigureCount; ++at) {
            into += '\t';
            if (const double value = valueAt(*row, at); !std::isnan(value)) {
                // Every digit a value kept, and bytes as a whole number rather than a power of ten.
                if (std::abs(value) >= 1e6) {
                    std::format_to(std::back_inserter(into), "{:.0f}", value);
                } else {
                    std::format_to(std::back_inserter(into), "{:.7g}", value);
                }
            }
        }
        into += '\n';
    }
}
} // namespace Vitals
