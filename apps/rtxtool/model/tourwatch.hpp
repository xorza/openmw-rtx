#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <components/rtx/renderer/crossinghold.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/worldlack.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

#include "benchrun.hpp"
#include "expectations.hpp"
#include "finding.hpp"
#include "longestframes.hpp"
#include "measurewindow.hpp"

namespace RtxTool {
/// A shader stored a value that was not finite (`Rtx::NotFinite`), by the module that wrote it.
inline constexpr Vitals::Flag sNotFinite{ .mName = "not-finite", .mWeight = Vitals::Weight::Fault };

/// A claim of `check` the leg could answer failed at its end.
inline constexpr Vitals::Flag sCheckFailed{ .mName = "check", .mWeight = Vitals::Weight::Fault };

/// A cell the leg covers never stood whole while the player was in its column, every frame there lacking a
/// cell or shown content: the flight outran the streaming.
inline constexpr Vitals::Flag sOutrun{ .mName = "outrun", .mWeight = Vitals::Weight::Fault };

/// A leg could not go on: the world never stood whole, a pause nobody closed.
inline constexpr Vitals::Flag sLegFailed{ .mName = "leg-failed", .mWeight = Vitals::Weight::Fault };

/// A cell the ring adopted inside the drawn reach after the leg stood whole: it appeared where it was seen.
inline constexpr Vitals::Flag sPop{ .mName = "pop", .mWeight = Vitals::Weight::Fault };

/// What the closing leg came to past where the first leg began: memory or the median frame.
inline constexpr Vitals::Flag sGrowth{ .mName = "growth", .mWeight = Vitals::Weight::Cost };

/// A measured frame on which a shown mesh stood nothing: the placement stood after its first frame.
inline constexpr Vitals::Flag sLateStand{ .mName = "late-stand", .mWeight = Vitals::Weight::Cost };

/// A shown texture raised a level in view on a measured frame.
inline constexpr Vitals::Flag sLevelStep{ .mName = "level-step", .mWeight = Vitals::Weight::Cost };

/// A crossing held on the loading screen for its band (`Renderer::standWhole`): the flight outran the
/// predictions.
inline constexpr Vitals::Flag sHeldAtCrossing{ .mName = "held-at-crossing", .mWeight = Vitals::Weight::Cost };

/// Where the watcher pressed Home.
inline constexpr Vitals::Flag sMark{ .mName = "mark", .mWeight = Vitals::Weight::Sign };

/// **What one frame tells the watch**, the facts of the frame's report and of the world it decides by, as plain
/// values: what reads the game is the session's (`WorldWatch::frameOf`), so a test holds the judgement with no
/// world.
struct WatchFrame {
    /// Where the air's clocks stood, which a place taken at a leg's end stands under.
    Rtx::AirClock mAir{};

    /// The kernels that stored a value that was not finite on the frame the device answered for.
    std::span<const Rtx::NotFiniteStores> mNotFinite{};

    /// The cells the game holds active, in any order.
    std::span<const void* const> mActiveCells{};

    /// What the frame lacked of the whole world (`FrameReport::lack`), and the column of the exterior cell the
    /// player stood in, nothing for an interior.
    Rtx::WorldLack mLack{};
    std::optional<std::int32_t> mStandingColumn{};

    /// The span the frame's arrival closed, where the frame was measured (`Measurer::getMeasuredSpan`), and when
    /// it ended on the steady clock.
    std::optional<ClosedSpan> mMeasured{};
    std::int64_t mEndNs = 0;

    /// Cells the ring adopted inside the drawn reach (`Rtx::ExtractionStats::mCellsAdoptedInReach`), and shown
    /// textures the hand-over raised a level (`Rtx::ResidencyReport`).
    std::uint32_t mCellsAdoptedInReach = 0;
    std::uint32_t mLevelSteps = 0;

    /// What a crossing just before this frame held the game for, nothing where none did.
    std::optional<Rtx::CrossingHold> mHeldAtCrossing{};
};

/// Where a finding is met, read only where one takes a place: the stop that would put a camera back there and
/// the sky it stood under, which are the world's to say.
class FindingPlaces {
public:
    virtual FindingPlace read(std::string_view leg, std::uint32_t frame, const Rtx::AirClock& air) = 0;

    FindingPlaces(const FindingPlaces&) = delete;
    FindingPlaces& operator=(const FindingPlaces&) = delete;

protected:
    FindingPlaces() = default;
    ~FindingPlaces() = default;
};

/// What is met once the last frame of a leg is over, when the game may be gone: no eye, hour or sky.
class NoPlaces final : public FindingPlaces {
public:
    FindingPlace read(std::string_view leg, std::uint32_t frame, const Rtx::AirClock& air) override;
};

/// What a tour meets, turned into findings with the place each was met at: what the game raised on its board
/// (`docs/vitals.md`), and what only a flight has, which is the stores a shader made that were not
/// finite, by module; the cells a leg outran; the claims of `check` a leg failed at its end; a leg that failed; the
/// watcher's marks.
/// The only part of a tour that runs every frame, and a frame that finds nothing takes no place and builds no
/// string; the place is read when something is found (`FindingPlaces`).
class TourWatch {
public:
    /// @param paced whether the frames are held to the step, where a slow frame is the limiter's.
    /// @param expected what the content is known to meet, which fails no run (`--expected`).
    TourWatch(bool paced, Expectations expected);

    /// A leg begins, over a world that is waited for or stands already, whose first frame is then as whole as the
    /// last leg's last: what comes in where it is seen is a pop from there.
    void begin(const Stop& stop, WorldStands stands);

    /// One frame of the leg begun, whose picture is judged where it was measured: the frames ahead wait for the world.
    void frame(const WatchFrame& frame, FindingPlaces& places);

    /// What the game raised since the last ask, on the frame told last. **One about no thing, or told by time, is the
    /// leg's**: which leg hitched is what a reader asks of it, where a file refused is refused on all of them.
    void take(std::span<const Vitals::Incident> raised, FindingPlaces& places);

    /// The leg ended, `place` what it came to and `failed` the claims it asked that did not hold: those, the cells it
    /// covers that no frame stood whole in, and the closing leg's growth past the first.
    void endLeg(const Stop& stop, const BenchPlace& place, std::span<const Check> failed, FindingPlaces& places);

    /// The leg could not go on, for `why`.
    void failLeg(const Stop& stop, std::string_view why, FindingPlaces& places);

    /// Where the watcher pressed Home.
    void mark(FindingPlaces& places);

    const FindingTable& getTable() const { return mTable; }

    /// The tour's longest measured frames, as they stood on the screen, and when each ended.
    const LongestFrames& getLongest() const { return mLongest; }

private:
    /// Where this frame stands.
    FindingPlace readPlace(FindingPlaces& places) const;

    /// Adds a finding met now, its place read only where the table takes one.
    void add(const Vitals::Flag& flag, std::string_view detail, FindingPlaces& places, const FindingMet& met = {});

    bool mPaced = false;

    /// The leg's name and how many of its frames were seen.
    std::string mLeg;
    std::uint32_t mFrame = 0;

    /// The game's active cells on the frame before and on this one, sorted, which tell a frame the game loaded
    /// cells on: it changes its grid apart from the frame the player's own cell changes. Refilled each frame
    /// into room reserved for two grids.
    std::vector<const void*> mActive;
    std::vector<const void*> mLastActive;
    std::size_t mCellsLoaded = 0;

    LongestFrames mLongest;

    /// **What the frames of one column lacked of the whole world**, while the player stood in it: how many lacked
    /// nothing, and of the rest how many lacked each thing and the most they lacked. **A column is covered by a
    /// frame that lacks nothing, whether or not content arrived on it** (`docs/harness.md`), and a cell the flight
    /// outran says what its column's frames lacked, where the bare fault said nothing of which wait it was.
    struct ColumnSeen {
        std::int32_t mColumn = 0;
        std::uint32_t mFrames = 0;
        std::uint32_t mCoveringFrames = 0;
        std::uint32_t mCellFrames = 0;
        std::uint32_t mMissingFrames = 0;
        std::uint32_t mArrivalFrames = 0;

        /// The most the frames that lacked something lacked.
        Rtx::WorldLack mMost{};

        void take(const Rtx::WorldLack& lack);
        std::string describe() const;
    };

    /// The columns of the cells the leg covers, each once, in the leg's order.
    std::vector<ColumnSeen> mColumns;

    std::uint32_t mMeasured = 0;

    /// How often something was met in the leg, and where first.
    struct Met {
        FindingPlace mFirst;
        std::uint32_t mCount = 0;
    };

    /// Counts `count` more of what `met` follows, placed at this frame where it is the first.
    void note(std::optional<Met>& met, std::uint32_t count, FindingPlaces& places);

    /// Whether a frame of the leg stood whole yet, past which a cell adopted inside the reach is a pop; the pops,
    /// the measured frames a shown mesh stood nothing on, and the textures raised in view.
    bool mStoodWhole = false;
    std::optional<Met> mPops;
    std::optional<Met> mLateStands;
    std::optional<Met> mLevelSteps;

    /// The crossings held for their band: how many and how long in all, how many of them lacked something near
    /// and how long for that alone, which is what the game's own change holds for, the longest of those, and the
    /// longest of all and where it was met.
    struct Held {
        FindingPlace mWorst;
        Rtx::CrossingHold mWorstHold;
        Rtx::CrossingHold mWorstNear;
        double mTotalMs = 0.0;
        double mNearMs = 0.0;
        std::uint32_t mCount = 0;
        std::uint32_t mNearCount = 0;
    };

    std::optional<Held> mHeld;

    /// What the soak's first pass came to, once it is flown.
    std::optional<SoakFigures> mFirstPass;

    /// The last air the frames reported, which a place taken at a leg's end stands under.
    Rtx::AirClock mAir{};

    /// What a flag is counted under, refilled for each.
    std::string mDetail;

    FindingTable mTable;
};
} // namespace RtxTool
