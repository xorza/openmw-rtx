#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <components/common/text/algorithm.hpp>
#include <components/sky/weather.hpp>

#include "benchrun.hpp"
#include "exitstatus.hpp"
#include "expectations.hpp"
#include "flags.hpp"

namespace RtxTool {
/// The sky a finding was met under, as it crossed from one weather to the next.
struct FindingSky {
    Sky::Weather mLeft = Sky::Weather::Clear;
    Sky::Weather mArriving = Sky::Weather::Clear;
    float mCrossed = 0.0f;
};

/// Where a finding was met: the leg's stop, the leg's frame, the place the eye stood at
/// (`describeBlock`) with its hour, and the sky. One met past a leg's last frame is placed at its leg and frame
/// alone, with no eye, hour or sky.
struct FindingPlace {
    std::string mLeg;
    std::uint32_t mFrame = 0;

    /// How many cells the game made active on that frame: its loads, which run on the frame's own thread.
    std::size_t mCellsLoaded = 0;
    Place mStood{};
    std::optional<FindingSky> mSky{};
};

/// One finding: its flag, what it is, where it is placed, what it came to there, how often, and the worst figure it
/// came with.
struct Finding {
    const Vitals::Flag* mFlag = nullptr;
    std::string mDetail;
    FindingPlace mPlace;
    std::string mNote;
    std::uint64_t mCount = 0;
    double mWorst = 0.0;

    /// Whether the content is known to meet it (`Expectations`), which fails no run.
    bool mExpected = false;
};

/// What one meeting of a finding came to: its figure, how many times it is counted, and what it came to where
/// the finding is placed at it.
struct FindingMet {
    double mWorst = 0.0;
    std::uint64_t mTimes = 1;
    std::string_view mNote{};
};

/// The findings of a run, the same flag and detail counted once, **placed where its figure was worst** and, where it
/// has none, where it was first met. At most `sMost` faults and `sMost` of the rest: past either a finding is counted
/// as dropped, by its flag, so a content whose every frame finds something holds the run's memory to a bound and still
/// says how many. A cost never takes a fault's room, and a cost the line fails on fails the run dropped as it does
/// held.
class FindingTable {
public:
    static constexpr std::size_t sMost = 2048;

    FindingTable() = default;

    /// A table that holds what `expected` names as the content's known findings, which fail no run.
    explicit FindingTable(Expectations expected)
        : mExpected(std::move(expected)) {}

    /// Whether adding a finding of `flag` and `detail` with figure `worst` takes its place, which a caller asks
    /// before it reads one: one not held with room for it, or one that `worst` is worse than.
    bool takesPlace(const Vitals::Flag& flag, std::string_view detail, double worst = 0.0) const;

    /// Counts a finding of `flag` and `detail` `met.mTimes` more, at `place` and with `met.mNote` where it takes
    /// its place, or as dropped where there is no room for it.
    void add(const Vitals::Flag& flag, std::string_view detail, const FindingPlace& place, const FindingMet& met = {});

    std::span<const Finding> getFindings() const { return mFindings; }

    /// A flag met, and how many of its findings were met past the bound.
    struct Dropped {
        const Vitals::Flag* mFlag = nullptr;
        std::uint64_t mCount = 0;
    };

    std::uint64_t getDropped(const Vitals::Flag& flag) const;

    std::span<const Dropped> getDropped() const { return mDropped; }

    /// Failed where a fault was found or a flag `failOn` names, held or dropped, that is not expected, else passed.
    ExitStatus statusUnder(FlagList failOn) const;

    /// What the content is known to meet that this run never met: an expectation gone stale, which the report
    /// names so its file is kept to what the content still does.
    std::vector<const Expectation*> getUnmet() const;

private:
    const Finding* find(const Vitals::Flag& flag, std::string_view detail) const;
    Finding* find(const Vitals::Flag& flag, std::string_view detail);
    bool hasRoom(const Vitals::Flag& flag) const;

    /// Asked by a view, so a lookup builds no string.
    using DetailIndex = std::unordered_map<std::string, std::uint32_t, StringHash, std::equal_to<>>;

    Expectations mExpected;
    std::vector<Finding> mFindings;

    /// Where each finding stands in `mFindings`, by its flag and then its detail: a finding met on every frame of
    /// a long tour was a walk of the whole table each time.
    std::unordered_map<const Vitals::Flag*, DetailIndex> mIndex;
    std::size_t mFaults = 0;

    /// One a flag that dropped any, in the order they first did.
    std::vector<Dropped> mDropped;
};

/// What a soak's two passes are held to each other by: what the place has in use — the content's vertices and
/// indices, the instances placed, the structures' live bytes and the textures something names — and the median
/// frame. Never what the renderer holds room for: a table keeps the room the flight's peak took (`PlacementTable`'s
/// slots, the content's run ends), and the device the textures that rest (`TextureTable`), which the closing pass
/// inherits from the whole tour and which no leak is. The textures by their count, which the scene and the
/// content both state exactly, where the bytes of a texture that rests are the host's figure and not the device's.
struct SoakFigures {
    std::uint32_t mVerticesUsed = 0;
    std::uint32_t mIndicesUsed = 0;
    std::uint32_t mInstances = 0;
    std::uint64_t mStructureLiveBytes = 0;
    std::uint32_t mTextures = 0;
    double mMedianMs = 0.0;
    std::uint64_t mOpenFiles = 0;

    static SoakFigures of(const BenchPlace& place);
};

/// How far a figure may come back above where the first pass left it before it is growth: past a run's noise
/// on the median and past the residency a texture's arrival moves, and short of a leak a soak is for.
inline constexpr double sGrowthShare = 0.10;

/// How many more files may stand open than after the first pass: a sound that plays is read from its open file.
inline constexpr std::uint64_t sOpenFilesMore = 16;

/// What the pass `again` came to past `first`, every figure beside its first, where one grew past
/// `sGrowthShare` or the files past `sOpenFilesMore`; or nothing.
std::optional<std::string> describeGrowth(const SoakFigures& first, const SoakFigures& again);

/// The findings as a person reads them after a tour: the faults first, then the costs and the signs, worst first, each
/// flag and detail once with how often and where it is placed, the block a `view`, a `shot` or a `bench` stands at
/// under it; and the counts past the table's bound, by flag.
std::string describeFindings(const FindingTable& table);

/// How many findings a table holds of each standing in the report: by their weight, and those the content is known to
/// meet.
struct FindingCounts {
    std::size_t mFaults = 0;
    std::size_t mCosts = 0;
    std::size_t mSigns = 0;
    std::size_t mExpected = 0;

    bool operator==(const FindingCounts& other) const = default;
};

FindingCounts countFindings(const FindingTable& table);

/// The counts as a line of the run's record (`recordHeaderLine`), `{"findings": …}`: what a tour's driver reads,
/// where it read the report's wording. A tour adds one after every leg, and the last stands.
std::string recordFindingsLine(const FindingCounts& counts);
} // namespace RtxTool
