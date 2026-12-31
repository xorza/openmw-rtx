#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <components/common/language/namedenum.hpp>

namespace Upscaling {
/// Which upscaler the player asked for: `[RTX] upscaler`, none or whose arithmetic turns the traced
/// extent into the shown one. The quality mode stays `Upscale`. **Made once with the renderer**, by
/// the user's decision: every change of it asks for a restart, and `Off` makes no upscaler at all,
/// so the frame is traced at the size it is shown at under the renderer's denoisers alone.
enum class UpscalerChoice {
    Off,
    Fsr,
    Dlss,
};

/// How an `UpscalerChoice` is spelled in a setting file and in a report — the one list of the
/// names, as `sUpscaleNames` is for the modes.
inline constexpr NamedEnum sUpscalerNames{ std::array{
    std::pair{ UpscalerChoice::Off, std::string_view("off") },
    std::pair{ UpscalerChoice::Fsr, std::string_view("fsr") },
    std::pair{ UpscalerChoice::Dlss, std::string_view("dlss") },
} };

/// The upscalers the launcher and the settings window list, in the order both list them:
/// none first, then the two upscalers. Every value `sUpscalerNames` spells, in its
/// order, so a value added there stops the build until each menu gives it a label.
inline constexpr std::array<UpscalerChoice, sUpscalerNames.mNames.size()> sUpscalerMenu = sUpscalerNames.values();
static_assert(sUpscalerMenu.back() == UpscalerChoice::Dlss, "DLSS last, so a menu without it is a prefix");

/// The upscalers a menu offers: every one of `sUpscalerMenu`, DLSS only where `dlss` holds. A
/// prefix of the menu, so an interface's labels for it are the same prefix of its labels.
constexpr std::span<const UpscalerChoice> offeredUpscalers(const bool dlss) {
    return std::span(sUpscalerMenu).first(dlss ? sUpscalerMenu.size() : sUpscalerMenu.size() - 1);
}

/// What an `[RTX] upscaler` that names nothing is read as, by the user's decision: FSR, the shipped default,
/// which runs on every card the renderer does. A file an older build wrote holds `auto`.
inline constexpr UpscalerChoice sUpscalerUnread = UpscalerChoice::Fsr;

/// What the launcher selects and saves for a stored kind: `Dlss` whose library is not installed
/// becomes `Fsr`, so a missing library cannot leave a setting the game must refuse to start.
constexpr UpscalerChoice launcherUpscaler(const UpscalerChoice saved, const bool installed) {
    return saved == UpscalerChoice::Dlss && !installed ? UpscalerChoice::Fsr : saved;
}

/// How the frame gets from the size it is traced at to the size it is shown at — a quality
/// level rather than a ratio, because the ratio is the upscaler's: `upscaleRatio`.
enum class Upscale {
    /// Trace and present at the same size, with no upscaler in the frame at all: the denoisers
    /// and nothing after them, and no anti-aliasing. What a renderer made with no upscaler
    /// (`UpscalerChoice::Off`) traces every frame at, and what one made with an upscaler can
    /// pass it by at, for a reference picture of the same run; never a setting
    /// (`sUpscaleModeNames`).
    Off,

    /// The fewest pixels traced for a given output.
    UltraPerformance,

    Performance,
    Balanced,
    Quality,

    /// No upscaling, but still the upscaler: render and output are the same size and it only
    /// reconstructs across frames. What separates the upscale from the reconstruction, when a
    /// frame comes out softer than the reference and the question is which softened it.
    Native,
};

/// How an `Upscale` is spelled in a report, and with `Off` left out on a command line and in a
/// setting file (`sUpscaleModeNames`) — the one list of the names, so a mode added here reaches
/// the parser, the report and every line of prose that offers the modes at once.
inline constexpr NamedEnum sUpscaleNames{ std::array{
    std::pair{ Upscale::Off, std::string_view("off") },
    std::pair{ Upscale::UltraPerformance, std::string_view("ultraperformance") },
    std::pair{ Upscale::Performance, std::string_view("performance") },
    std::pair{ Upscale::Balanced, std::string_view("balanced") },
    std::pair{ Upscale::Quality, std::string_view("quality") },
    std::pair{ Upscale::Native, std::string_view("native") },
} };

/// The modes an upscaler runs at, as `[RTX] upscale` and `--upscale` spell them: every mode
/// `sUpscaleNames` spells but `Off`, which is no upscaler's mode but the absence of one, chosen as
/// `UpscalerChoice::Off`.
inline constexpr NamedEnum sUpscaleModeNames = NamedEnum<Upscale, sUpscaleNames.mNames.size() - 1>([] {
    static_assert(sUpscaleNames.mNames.front().first == Upscale::Off, "Off first, so the rest are the modes");
    std::array<std::pair<Upscale, std::string_view>, sUpscaleNames.mNames.size() - 1> modes{};
    std::ranges::copy(std::span(sUpscaleNames.mNames).subspan(1), modes.begin());
    return modes;
}());

/// The modes the launcher and the settings window offer, in the order both list them: fewest
/// pixels traced to every pixel. Every mode `sUpscaleModeNames` spells, in its order, so a mode
/// added there stops the build until each menu gives it a label, and whatever `[RTX] upscale`
/// holds is one the menus offer.
inline constexpr std::array<Upscale, sUpscaleModeNames.mNames.size()> sUpscaleMenu = sUpscaleModeNames.values();

/// Whether a mode runs the upscaler at all, which every mode but `Off` does — `Native` too.
constexpr bool upscales(Upscale mode) {
    return mode != Upscale::Off;
}
} // namespace Upscaling
