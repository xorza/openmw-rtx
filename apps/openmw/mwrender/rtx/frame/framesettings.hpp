#pragma once

#include <cstdint>
#include <optional>

#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/verticalsync.hpp>
#include <components/settings/categories.hpp>

namespace Rtx
{
    class Renderer;
}

namespace MWRender
{
    struct RtxSettings;

    /// What a menu moved since the last frame, applied at the next one's start: each can rebuild the targets or the
    /// swapchain and fail, and a failure inside a `noexcept` call of the menu's ends the process unexplained.
    class FrameSettings
    {
    public:
        /// @param upscale what the run upscales by until the menu moves it.
        explicit FrameSettings(Rtx::Upscale upscale)
            : mUpscale(upscale)
        {
        }

        /// Takes what `changed` names off `settings`, and says it in the log.
        ///
        /// @param settings what the registry means now (`RtxSettings::derive`).
        /// @param standing the upscaler the renderer was made with: a mode moves under it and waits under none, the
        ///        upscaler the menu now names being the next start's.
        /// @return the land's reach where that moved, which is the mirror's to follow at once.
        [[nodiscard]] std::optional<Rtx::LandReach> take(
            const Settings::CategorySettingVector& changed, const RtxSettings& settings, Rtx::UpscalerChoice standing);

        void setVerticalSync(Rtx::VerticalSync mode) { mPending.mVerticalSync = mode; }

        /// Sets `renderer` to what is asked: the upscaling where it is not the one that stands, and what the menu moved
        /// since the last call, once.
        ///
        /// @param stopUpscale what the run's stop upscales by in place of the settings (`RtxRun::getUpscale`).
        void apply(Rtx::Renderer& renderer, std::optional<Rtx::Upscale> stopUpscale);

    private:
        struct Pending
        {
            std::optional<std::uint32_t> mAnisotropy;
            std::optional<float> mGamma;
            std::optional<bool> mHdr;
            std::optional<bool> mIndirectLighting;
            std::optional<std::uint32_t> mBounceRays;
            std::optional<Rtx::VerticalSync> mVerticalSync;
        };

        Rtx::Upscale mUpscale;
        Pending mPending;
    };
}
