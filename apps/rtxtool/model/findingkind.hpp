#pragma once

#include <cstdint>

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
        /// cell or demanded content: the flight outran the streaming.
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

        /// A measured frame on which a demanded texture drew the stand-in.
        StandInDrawn,

        /// A demanded texture planned coarser than it wants for more than `sBelowWantFramesMost` measured frames on
        /// end.
        BelowWant,

        /// A cell the ring adopted inside the drawn reach after the leg stood whole: it appeared where it was seen.
        Pop,

        /// A measured frame on which a demanded mesh stood nothing: the placement stood after its first frame.
        LateStand,

        /// A demanded texture raised a level in view on a measured frame.
        LevelStep,

        /// A crossing held on the loading screen for its band (`Renderer::standWhole`): the flight outran the
        /// predictions.
        HeldAtCrossing,

        /// Where the watcher pressed Home.
        Mark,

        Count,
    };
}
