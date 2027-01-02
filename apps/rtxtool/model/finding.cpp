#include "finding.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/common/bytes/mebibytes.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/sky/weather.hpp>
#include <components/vitals/flag.hpp>

#include "hourdescription.hpp"
#include "placefigures.hpp"
#include "stopdescription.hpp"

namespace RtxTool {
namespace {
std::string describeSky(const FindingSky& sky) {
    if (sky.mLeft == sky.mArriving) {
        return std::string(Sky::nameOf(sky.mLeft));
    }
    return std::format("{} to {} {:.0f}%", Sky::nameOf(sky.mLeft), Sky::nameOf(sky.mArriving), 100.0f * sky.mCrossed);
}

/// Where `place` stands, as much of it as is known: the leg and its frame, the day and the hour, the sky.
std::string describePlace(const FindingPlace& place) {
    std::string text = std::format("{} frame {}", place.mLeg, place.mFrame);
    if (place.mCellsLoaded > 0) {
        text += std::format(", the game loading {} cells", place.mCellsLoaded);
    }
    if (const std::optional<float> hour = place.mStood.mSky.mHour) {
        text += std::format(", day {} {}", place.mStood.mSky.mDay.value_or(0) + 1, describeHour(*hour));
    }
    if (place.mSky.has_value()) {
        text += std::format(" under {}", describeSky(*place.mSky));
    }
    return text;
}
} // namespace

const Finding* FindingTable::find(const Vitals::Flag& flag, const std::string_view detail) const {
    const auto index = mIndex.find(&flag);
    if (index == mIndex.end()) {
        return nullptr;
    }
    const auto found = index->second.find(detail);
    return found == index->second.end() ? nullptr : &mFindings[found->second];
}

Finding* FindingTable::find(const Vitals::Flag& flag, const std::string_view detail) {
    // The one search, for both: the table is this object's own, so what it finds may be changed.
    return const_cast<Finding*>(std::as_const(*this).find(flag, detail));
}

bool FindingTable::hasRoom(const Vitals::Flag& flag) const {
    const std::size_t held = flag.mWeight == Vitals::Weight::Fault ? mFaults : mFindings.size() - mFaults;
    return held < sMost;
}

bool FindingTable::takesPlace(const Vitals::Flag& flag, const std::string_view detail, const double worst) const {
    if (const Finding* held = find(flag, detail)) {
        return worst > held->mWorst;
    }
    return hasRoom(flag);
}

void FindingTable::add(
    const Vitals::Flag& flag,
    const std::string_view detail,
    const FindingPlace& place,
    const FindingMet& met
) {
    if (Finding* held = find(flag, detail)) {
        held->mCount += met.mTimes;
        if (met.mWorst > held->mWorst) {
            held->mWorst = met.mWorst;
            held->mPlace = place;
            held->mNote = met.mNote;
        }
        return;
    }
    if (!hasRoom(flag)) {
        const auto dropped = std::ranges::find(mDropped, &flag, &Dropped::mFlag);
        (dropped != mDropped.end() ? *dropped : mDropped.emplace_back(Dropped{ .mFlag = &flag })).mCount += met.mTimes;
        return;
    }
    mFaults += flag.mWeight == Vitals::Weight::Fault ? 1 : 0;
    mIndex[&flag].emplace(detail, static_cast<std::uint32_t>(mFindings.size()));
    mFindings.push_back(
        Finding{ .mFlag = &flag,
            .mDetail = std::string(detail),
            .mPlace = place,
            .mNote = std::string(met.mNote),
            .mCount = met.mTimes,
            .mWorst = met.mWorst,
            .mExpected = mExpected.expects(flag, detail) }
    );
}

std::uint64_t FindingTable::getDropped(const Vitals::Flag& flag) const {
    const auto dropped = std::ranges::find(mDropped, &flag, &Dropped::mFlag);
    return dropped == mDropped.end() ? 0 : dropped->mCount;
}

ExitStatus FindingTable::statusUnder(const FlagList failOn) const {
    const auto fails = [&](const Vitals::Flag* const flag) {
        return flag->mWeight == Vitals::Weight::Fault || std::ranges::find(failOn, flag) != failOn.end();
    };
    const bool isFailed = std::ranges::any_of(mDropped, [&](const Dropped& dropped) { return fails(dropped.mFlag); })
        || std::ranges::any_of(mFindings, [&](const Finding& finding) {
               return !finding.mExpected && fails(finding.mFlag);
           });
    return isFailed ? ExitStatus::Failed : ExitStatus::Passed;
}

std::vector<const Expectation*> FindingTable::getUnmet() const {
    std::vector<const Expectation*> unmet;
    for (const Expectation& expected : mExpected.getEntries()) {
        if (find(*expected.mFlag, expected.mDetail) == nullptr) {
            unmet.push_back(&expected);
        }
    }
    return unmet;
}

SoakFigures SoakFigures::of(const BenchPlace& place) {
    return SoakFigures{ .mVerticesUsed = place.mHeld.mContent.mVerticesUsed,
        .mIndicesUsed = place.mHeld.mContent.mIndicesUsed,
        .mInstances = place.mHeld.mScene.mInstances.mPlaced,
        .mStructureLiveBytes = place.mHeld.mScene.mStructureLiveBytes,
        .mTextures = place.mHeld.mScene.mTextureCount
            - std::min(place.mHeld.mScene.mTextureCount, place.mHeld.mContent.mRestingTextures),
        .mMedianMs = place.at(Rtx::Timing::Frame).mMedian,
        .mOpenFiles = place.mDisk.mOpenNow };
}

std::optional<std::string> describeGrowth(const SoakFigures& first, const SoakFigures& again) {
    const auto grew = [](const double before, const double after) { return after > before * (1.0 + sGrowthShare); };
    if (!grew(first.mVerticesUsed, again.mVerticesUsed) && !grew(first.mIndicesUsed, again.mIndicesUsed)
        && !grew(first.mInstances, again.mInstances)
        && !grew(static_cast<double>(first.mStructureLiveBytes), static_cast<double>(again.mStructureLiveBytes))
        && !grew(first.mTextures, again.mTextures) && !grew(first.mMedianMs, again.mMedianMs)
        && again.mOpenFiles <= first.mOpenFiles + sOpenFilesMore) {
        return std::nullopt;
    }

    return std::format(
        "the first leg again came to {} vertices in use against {}, {} indices against {}, {} instances against "
        "{}, {:.1f} MiB of live structures against {:.1f}, {} textures named against {}, a {:.2f} ms "
        "median frame against {:.2f}, and {} open files against {}",
        again.mVerticesUsed, first.mVerticesUsed, again.mIndicesUsed, first.mIndicesUsed, again.mInstances,
        first.mInstances, Common::mebibytes(again.mStructureLiveBytes), Common::mebibytes(first.mStructureLiveBytes),
        again.mTextures, first.mTextures, again.mMedianMs, first.mMedianMs, again.mOpenFiles, first.mOpenFiles
    );
}

namespace {
/// Where a finding stands in the report: by its weight, and last where the content is known to meet it.
enum class Rank : std::uint8_t { Fault, Cost, Sign, Known };

Rank rankOf(const Finding& finding) {
    if (finding.mExpected) {
        return Rank::Known;
    }
    switch (finding.mFlag->mWeight) {
        case Vitals::Weight::Fault:
            return Rank::Fault;
        case Vitals::Weight::Cost:
            return Rank::Cost;
        case Vitals::Weight::Sign:
            break;
    }
    return Rank::Sign;
}

std::string_view nameOf(const Rank rank) {
    switch (rank) {
        case Rank::Fault:
            return "FAULT";
        case Rank::Cost:
            return "cost ";
        case Rank::Sign:
            return "sign ";
        case Rank::Known:
            break;
    }
    return "known";
}
} // namespace

FindingCounts countFindings(const FindingTable& table) {
    FindingCounts counts;
    for (const Finding& finding : table.getFindings()) {
        switch (rankOf(finding)) {
            case Rank::Fault:
                ++counts.mFaults;
                break;
            case Rank::Cost:
                ++counts.mCosts;
                break;
            case Rank::Sign:
                ++counts.mSigns;
                break;
            case Rank::Known:
                ++counts.mExpected;
                break;
        }
    }
    return counts;
}

std::string recordFindingsLine(const FindingCounts& counts) {
    return std::format(
        R"({{"findings": {{"faults": {}, "costs": {}, "signs": {}, "expected": {}}}}})"
        "\n",
        counts.mFaults, counts.mCosts, counts.mSigns, counts.mExpected
    );
}

std::string describeFindings(const FindingTable& table) {
    std::vector<const Finding*> ordered;
    for (const Finding& finding : table.getFindings()) {
        ordered.push_back(&finding);
    }
    // By rank, then by flag, the worst first within one.
    std::ranges::stable_sort(ordered, [](const Finding* a, const Finding* b) {
        if (rankOf(*a) != rankOf(*b)) {
            return rankOf(*a) < rankOf(*b);
        }
        if (a->mFlag != b->mFlag) {
            return a->mFlag->mName.getText() < b->mFlag->mName.getText();
        }
        return a->mWorst > b->mWorst;
    });

    const FindingCounts counts = countFindings(table);

    std::string dropped;
    for (const FindingTable::Dropped& past : table.getDropped()) {
        dropped += std::format(
            "{} {} {}", dropped.empty() ? ", past the table's bound:" : ",", past.mCount, past.mFlag->mName.getText()
        );
    }

    std::string text = std::format(
        "\ntour findings: {} faults, {} costs, {} signs, {} expected{}\n", counts.mFaults, counts.mCosts, counts.mSigns,
        counts.mExpected, dropped
    );
    for (const Expectation* stale : table.getUnmet()) {
        text += std::format(
            "\nUNMET [{}] {}: {}\n  expected and never met\n", stale->mName, stale->mFlag->mName.getText(),
            stale->mDetail
        );
    }
    for (const Finding* finding : ordered) {
        const FindingPlace& place = finding->mPlace;
        text += std::format(
            "\n{} {}: {}{}\n  {} at {}\n", nameOf(rankOf(*finding)), finding->mFlag->mName.getText(), finding->mDetail,
            finding->mCount > 1 ? std::format(", {} times", finding->mCount) : "",
            finding->mWorst > 0.0 ? "worst" : "first", describePlace(place)
        );
        if (!finding->mNote.empty()) {
            text += std::format("  {}\n", finding->mNote);
        }
        if (place.mStood.mStand.mEye.has_value()) {
            text += describeBlock(place.mStood);
        }
    }
    return text;
}
} // namespace RtxTool
