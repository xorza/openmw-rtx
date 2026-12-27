#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <components/rtx/renderer/framereport.hpp>

namespace RtxTool
{
    /// What a tour met. A fault fails the run; a cost is reported and ranked, and fails it only where the line asks
    /// (`--fail-on`); a mark is the watcher's own.
    enum class FindingKind : std::uint8_t
    {
        /// A shader stored a value that was not finite (`Rtx::NotFinite`), by the module that wrote it.
        NotFinite,

        /// The content gave something the renderer could not use (`Rtx::Refusals`), by kind; the log names it.
        Refused,

        /// A claim of `check` the leg could answer failed at its end.
        CheckFailed,

        /// The log said an error.
        LogError,

        /// A cell the leg covers never stood whole while the player was in its column, every frame there lacking a
        /// cell or shown content: the flight outran the streaming.
        Outrun,

        /// A leg could not go on: the world never stood whole, a pause nobody closed.
        LegFailed,

        /// A frame over the budget that took one and a half times the frame before it.
        Hitch,

        /// A leg's frames over the budget, counted once a leg with its worst.
        SlowFrames,

        /// The log said a warning.
        LogWarning,

        /// What the closing leg came to past where the first leg began: memory or the median frame.
        Growth,

        /// A resident the plan could fit nowhere at its floor, at the leg's most (`Rtx::ResidencyReport`).
        Starved,

        /// A measured frame on which a shown texture drew the stand-in.
        StandInDrawn,

        /// A shown texture planned coarser than it wants for more than `sBelowWantFramesMost` measured frames on
        /// end.
        BelowWant,

        /// A cell the ring adopted inside the drawn reach after the leg stood whole: it appeared where it was seen.
        Pop,

        /// A measured frame on which a shown mesh stood nothing: the placement stood after its first frame.
        LateStand,

        /// A shown texture raised a level in view on a measured frame.
        LevelStep,

        /// A crossing held on the loading screen for its band (`Renderer::standWhole`): the flight outran the
        /// predictions.
        HeldAtCrossing,

        /// Where the watcher pressed Home.
        Mark,

        Count,
    };

    /// What a kind is called on the line (`--fail-on`) and in the report.
    std::string_view findingName(FindingKind kind);

    /// The kind called `name`, or nothing.
    std::optional<FindingKind> findingNamed(std::string_view name);

    /// What a finding of a kind does to the run it is met in.
    enum class FindingVerdict : std::uint8_t
    {
        /// Fails it on its own.
        Fault,

        /// Is reported and ranked, and fails it where the line asks (`--fail-on`).
        Cost,

        /// Is the watcher's own word, and fails nothing.
        Mark,
    };

    FindingVerdict verdictOf(FindingKind kind);

    /// Every kind whose verdict is `verdict` as `--fail-on` spells it, comma separated: what its help lists.
    std::string listFindingKinds(FindingVerdict verdict);

    /// Which of its meetings a finding of a kind is placed at.
    enum class FindingPlaced : std::uint8_t
    {
        /// The first: a fault or a line of the log, met where it began.
        First,

        /// The worst, by its figure: a hitch or a leg's slow frames, stood at again where it cost most.
        Worst,
    };

    /// Where a finding of `kind` is placed.
    FindingPlaced placedOf(FindingKind kind);
}
