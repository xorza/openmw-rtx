#pragma once

#include <cstdint>

#include <components/settings/sanitizerimpl.hpp>
#include <components/settings/settingvalue.hpp>
#include <components/upscaling/upscaling.hpp>

namespace Settings {
/// The ray tracing renderer's own settings, read as they are wanted.
// An exception here ends the process, which is what this function means.
// NOLINTNEXTLINE(bugprone-exception-escape)
struct RTXCategory : WithIndex {
    using WithIndex::WithIndex;

    /// The most cells `distant land cells` takes: a bound on how much world a frame is asked to
    /// stand, and so on what the ring's ask costs. Nought stays nought, which hands the reach
    /// back to `viewing distance`.
    static constexpr float sMaxDistantLandCells = 30.0f;

    /// The fewest the two menus offer. A file may name fewer, and the launcher leaves such a
    /// value as it found it.
    static constexpr float sMinDistantLandCellsInMenu = 4.0f;

    /// The most bounce rays the eye's surface may trace, which the trace keeps a landing's list for.
    static constexpr std::int32_t sMaxBounceRays = 4;

    /// How far out from the eye the world is built, in cells: handed to the world mirror where the
    /// renderer is made and again when the menu moves it, so the rings, the air and the map follow one
    /// number. It is a property of the structure rays are cast against, not of the camera, which is
    /// what `viewing distance` is about (`Rtx::CellGrid::reachOf`).
    SettingValue<float> mDistantLandCells{ mIndex, "RTX", "distant land cells",
        makeClampSanitizerFloat(0.0f, sMaxDistantLandCells) };

    /// How hard the upscaler works, as `Upscaling::sUpscaleModeNames` spells the modes and read by it at
    /// load. Changing it rebuilds every target; under no upscaler it waits for one. `Upscaling::sUpscaleMenu`
    /// is what the launcher and the settings window offer of it.
    SettingValue<Upscaling::Upscale> mUpscale{ mIndex, "RTX", "upscale" };

    /// Which upscaler does the work, or none, as `Upscaling::sUpscalerNames` spells them. Read once where
    /// the renderer is made, because each brings its own histories and pipelines.
    SettingValue<Upscaling::UpscalerChoice> mUpscaler{ mIndex, "RTX", "upscaler" };

    /// Whether the picture is shown in HDR where the window's display takes it (`Rtx::RenderProfile::mHdr`):
    /// asked, whatever the display, so a window moved to one that does follows.
    SettingValue<bool> mHdr{ mIndex, "RTX", "hdr" };

    /// Whether the eye's surface traces bounces, or the record's ambient stands on it:
    /// `Rtx::SamplingSwitches::mIndirect`, handed to the renderer where it is made and again when
    /// the menu moves it, as the count below is.
    SettingValue<bool> mIndirectLighting{ mIndex, "RTX", "indirect lighting" };

    /// How many bounce rays the eye's surface traces a frame: `Rtx::SamplingSwitches::mBounceRays`.
    SettingValue<std::int32_t> mBounceRays{ mIndex, "RTX", "bounce rays", makeClampSanitizerInt(1, sMaxBounceRays) };
};
} // namespace Settings
