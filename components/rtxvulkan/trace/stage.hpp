#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/gbuffer.h>

#include "tracetuple.hpp"

namespace Rtx
{
    /// A stage of the trace, and its row of `sStages`.
    enum class Stage : std::uint8_t
    {
        Visibility,
        Water,
        Paint,
        Direct,
        LampLists,
        Media,
        Panes,
        Bounce,
        Landing,
        Unbounced,
    };

    /// What a stage's dispatch is sized by.
    enum class StageRuns : std::uint8_t
    {
        /// Every tile of the stored layout.
        Everywhere,

        /// The stage's list, an indirect dispatch.
        List,

        /// The stage's list and the two after it, a class's each (`StageClass`), a kernel a class.
        ClassLists,

        /// The list of the bounce ray being traced, the stage's first and a ray's after it.
        RayLandings,

        /// The lamp lists' grid, a tile a workgroup.
        LampTiles,
    };

    /// Which frames record a stage.
    enum class StageWhen : std::uint8_t
    {
        Always,

        /// A frame whose tuple has a sea.
        Sea,

        /// And whose sun is up, to cast shafts in it.
        SeaUnderSun,

        /// Once a bounce ray: consecutive rows so marked are recorded together, ray by ray.
        EachBounceRay,

        /// A frame of no bounce ray.
        NoBounceRay,
    };

    /// One stage: its module, which several rows may share, the name its kernels are made and reported under, the
    /// zone it is timed in, how its dispatch is sized, the list it runs over (`Shaders::STAGE_LIST_*`,
    /// `STAGE_DISPATCH_LANDING`; nought where it runs over none) and the frames that record it.
    struct StageRow
    {
        std::string_view mModule;
        std::string_view mName;
        FrameZone mZone;
        StageRuns mRuns;
        std::uint32_t mList;
        StageWhen mWhen;
    };

    /// The trace's stages in the order a frame records them, a row a `Stage`: the one statement of the order
    /// (`docs/architecture.md`, "A stage a kernel, in one fixed order"), which the record, the compile and the
    /// kernels' listing all walk. Every one a dispatch and not a launch, since every ray it casts is a ray query.
    /// The trace over every pixel, which lists the tiles the later stages run over; the water's walk over those
    /// where the eye met the sea; the paint of the solids a layer lies on, timed with the direct light it is lit
    /// by; the solid's direct light, and behind it this frame's lamp lists, made of the lamps its rays reached; the
    /// sun's shafts through the water; the layers laid over that light; the bounce and its landing, once for each
    /// of the frame's bounce rays; and in their place, where no bounce is traced, the ambient's stage, which
    /// writes the channels every pass after it reads.
    inline constexpr std::array<StageRow, 10> sStages{ {
        { "visibility.comp.spv", "visibility", FrameZone::Trace, StageRuns::Everywhere, 0, StageWhen::Always },
        { "visibility.comp.spv", "water", FrameZone::Water, StageRuns::List, Shaders::STAGE_LIST_WATER,
            StageWhen::Sea },
        { "paint.comp.spv", "paint", FrameZone::Direct, StageRuns::List, Shaders::STAGE_LIST_PAINT, StageWhen::Always },
        { "direct.comp.spv", "direct", FrameZone::Direct, StageRuns::ClassLists, Shaders::STAGE_LIST_SOLID,
            StageWhen::Always },
        { "lamplists.comp.spv", "lamp lists", FrameZone::Direct, StageRuns::LampTiles, 0, StageWhen::Always },
        { "media.comp.spv", "media", FrameZone::Media, StageRuns::List, Shaders::STAGE_LIST_MEDIA,
            StageWhen::SeaUnderSun },
        { "panes.comp.spv", "panes", FrameZone::Panes, StageRuns::ClassLists, Shaders::STAGE_LIST_PANES,
            StageWhen::Always },
        { "bounce.comp.spv", "bounce", FrameZone::Bounce, StageRuns::ClassLists, Shaders::STAGE_LIST_SOLID,
            StageWhen::EachBounceRay },
        { "landing.comp.spv", "landing", FrameZone::Landing, StageRuns::RayLandings, Shaders::STAGE_DISPATCH_LANDING,
            StageWhen::EachBounceRay },
        { "unbounced.comp.spv", "unbounced", FrameZone::Bounce, StageRuns::ClassLists, Shaders::STAGE_LIST_SOLID,
            StageWhen::NoBounceRay },
    } };

    static_assert(static_cast<std::size_t>(Stage::Unbounced) + 1 == sStages.size(), "a stage with no row");

    constexpr const StageRow& rowOf(const Stage stage)
    {
        return sStages[static_cast<std::size_t>(stage)];
    }

    /// What of a frame decides which stages it records.
    struct StageFrame
    {
        TraceTuple mTuple;

        /// Whether the sun lights anything (`Shaders::lights`).
        bool mSunUp = true;

        std::uint32_t mBounceRays = 1;
    };

    /// Whether a frame of `frame` records a stage of `when`.
    constexpr bool recordsIn(const StageWhen when, const StageFrame& frame)
    {
        switch (when)
        {
            case StageWhen::Always:
                return true;
            case StageWhen::Sea:
                return frame.mTuple.mSea;
            case StageWhen::SeaUnderSun:
                return frame.mTuple.mSea && frame.mSunUp;
            case StageWhen::EachBounceRay:
                return frame.mBounceRays > 0;
            case StageWhen::NoBounceRay:
                return frame.mBounceRays == 0;
        }
        return false;
    }

    /// Whether any frame of `tuple` records a stage of `when`, and so whether the tuple has a kernel of it: under
    /// a sun, with a bounce ray or with none, as the stage asks.
    constexpr bool madeFor(const StageWhen when, const TraceTuple tuple)
    {
        return recordsIn(when,
            StageFrame{ .mTuple = tuple, .mSunUp = true, .mBounceRays = when == StageWhen::NoBounceRay ? 0u : 1u });
    }
}
