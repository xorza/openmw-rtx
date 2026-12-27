#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#include <components/rtx/options/namedenum.hpp>
#include <components/rtx/shaders/gbuffer.h>

namespace Rtx
{
    /// A stretch of a frame the device times (`GpuSpan`), one a pass. A name and not a number in
    /// the report, the capture's labels and the checkpoints a lost device leaves; a value here,
    /// so a reader that wants one zone asks for it by what it is.
    enum class FrameZone : std::uint8_t
    {
        Blas,

        /// The bottom levels a hand-over copies (`CopyStructure`): made tight, or moved whole out of a
        /// draining slab.
        Compact,
        Refit,
        Tlas,
        Skin,

        /// What the textures that arrived are made with on the device, a zone a phase of the run
        /// (`TextureArrival::record`): every normal map's spread and every sprite's light bake.
        Spread,
        Bake,

        /// The ground composites that arrived, baked and encoded in the placement after
        /// (`TextureArray::bakeComposites`).
        Ground,
        Ripples,
        Waves,
        Shelter,
        Emitters,
        Air,
        Column,

        /// The trace's stages, each in the zone its row names (`sStages`): the visibility stage's
        /// eye and peel, the water's walk, then the solid's direct light with its paint and the
        /// lamp lists made behind it, the shafts in the water, the layers, the bounce and its
        /// landing.
        Trace,
        Water,
        Direct,
        Media,
        Panes,
        Bounce,
        Landing,
        Puffs,
        Sprites,
        Shade,
        /// The denoisers before the wavelet, a zone a stage and not a family: their families read
        /// nothing another writes, so a stage records a dispatch of each behind one barrier
        /// (`DenoisePasses::record`). The temporal passes — the accumulator, the shadow masks, the
        /// glossy and the pane filters; the clamps and the shadow tiles; and the shadow filter's
        /// three levels.
        Temporal,
        Clamp,
        Shadow,

        /// The wavelet, a zone a level (`AtrousPass`): the wide first level, which writes the history,
        /// and the narrow three, so a change to one is measured apart from the others.
        Filter0,
        Filter1,
        Filter2,
        Filter3,

        Composite,
        Upscale,
        Bloom,
        Exposure,
        Glare,
        Tone,
        Lines,
        Digest,

        /// The queue held after the trace (`RenderProfile::mStressOverlapMs`), which the harness's
        /// `QueueHeld` check reads back.
        Stress,

        Count,
    };

    inline constexpr std::size_t sFrameZoneCount = static_cast<std::size_t>(FrameZone::Count);

    /// The most times one frame opens a zone, which the device's timer holds each to: once, since a
    /// zone is one stretch of a frame's commands and what the device counts over it one query's,
    /// which no reader adds up from two. More only where a frame repeats the same work whole: a
    /// bounce ray's stages, once a ray; the curve, again into a summed run's second store; and what
    /// a placement records, where a caller places the world again before it traces, which the game
    /// never does.
    constexpr std::uint32_t frameOpensMax(const FrameZone zone)
    {
        switch (zone)
        {
            case FrameZone::Blas:
            case FrameZone::Compact:
            case FrameZone::Refit:
            case FrameZone::Tlas:
            case FrameZone::Skin:
            case FrameZone::Spread:
            case FrameZone::Bake:
            case FrameZone::Ground:
            case FrameZone::Tone:
                return 2;
            case FrameZone::Bounce:
            case FrameZone::Landing:
                return Shaders::MAX_BOUNCE_RAYS;
            default:
                return 1;
        }
    }

    /// What the report and a capture's label call each zone. Literals, so a name's `data()` is a C
    /// string.
    inline constexpr NamedEnum sFrameZoneNames{ std::array{
        std::pair{ FrameZone::Blas, std::string_view("blas") },
        std::pair{ FrameZone::Compact, std::string_view("compact") },
        std::pair{ FrameZone::Refit, std::string_view("refit") },
        std::pair{ FrameZone::Tlas, std::string_view("tlas") },
        std::pair{ FrameZone::Skin, std::string_view("skin") },
        std::pair{ FrameZone::Spread, std::string_view("spread") },
        std::pair{ FrameZone::Bake, std::string_view("bake") },
        std::pair{ FrameZone::Ground, std::string_view("ground") },
        std::pair{ FrameZone::Ripples, std::string_view("ripples") },
        std::pair{ FrameZone::Waves, std::string_view("waves") },
        std::pair{ FrameZone::Shelter, std::string_view("shelter") },
        std::pair{ FrameZone::Emitters, std::string_view("emitters") },
        std::pair{ FrameZone::Air, std::string_view("air") },
        std::pair{ FrameZone::Column, std::string_view("column") },
        std::pair{ FrameZone::Trace, std::string_view("trace") },
        std::pair{ FrameZone::Water, std::string_view("water") },
        std::pair{ FrameZone::Direct, std::string_view("direct") },
        std::pair{ FrameZone::Media, std::string_view("media") },
        std::pair{ FrameZone::Panes, std::string_view("panes") },
        std::pair{ FrameZone::Bounce, std::string_view("bounce") },
        std::pair{ FrameZone::Landing, std::string_view("landing") },
        std::pair{ FrameZone::Puffs, std::string_view("puffs") },
        std::pair{ FrameZone::Sprites, std::string_view("sprites") },
        std::pair{ FrameZone::Shade, std::string_view("shade") },
        std::pair{ FrameZone::Temporal, std::string_view("temporal") },
        std::pair{ FrameZone::Clamp, std::string_view("clamp") },
        std::pair{ FrameZone::Shadow, std::string_view("shadow") },
        std::pair{ FrameZone::Filter0, std::string_view("filter0") },
        std::pair{ FrameZone::Filter1, std::string_view("filter1") },
        std::pair{ FrameZone::Filter2, std::string_view("filter2") },
        std::pair{ FrameZone::Filter3, std::string_view("filter3") },
        std::pair{ FrameZone::Composite, std::string_view("composite") },
        std::pair{ FrameZone::Upscale, std::string_view("upscale") },
        std::pair{ FrameZone::Bloom, std::string_view("bloom") },
        std::pair{ FrameZone::Exposure, std::string_view("exposure") },
        std::pair{ FrameZone::Glare, std::string_view("glare") },
        std::pair{ FrameZone::Tone, std::string_view("tone") },
        std::pair{ FrameZone::Lines, std::string_view("lines") },
        std::pair{ FrameZone::Digest, std::string_view("digest") },
        std::pair{ FrameZone::Stress, std::string_view("stress") },
    } };
}
