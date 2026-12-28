#include "framesettings.hpp"

#include <optional>
#include <string>
#include <utility>

#include <apps/openmw/mwrender/rtx/run/rtxsettings.hpp>
#include <apps/openmw/mwrender/rtx/run/runsetup.hpp>
#include <components/debug/debuglog.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/settings/categories.hpp>

namespace MWRender
{
    std::optional<Rtx::LandReach> FrameSettings::take(
        const Settings::CategorySettingVector& changed, const RtxSettings& settings, const Rtx::UpscalerChoice standing)
    {
        const bool indirect = changed.contains({ "RTX", "indirect lighting" });
        const bool bounceRays = changed.contains({ "RTX", "bounce rays" });
        const bool reach
            = changed.contains({ "RTX", "distant land cells" }) || changed.contains({ "Camera", "viewing distance" });
        const bool anisotropy = changed.contains({ "General", "anisotropy" });
        const bool gamma = changed.contains({ "Video", "gamma" });
        const bool hdr = changed.contains({ "RTX", "hdr" });

        if (changed.contains({ "RTX", "upscale" }) && standing != Rtx::UpscalerChoice::Off)
            mUpscale = settings.mUpscale;
        if (anisotropy)
            mPending.mAnisotropy = settings.mAnisotropy;
        if (gamma)
            mPending.mGamma = settings.mGamma;
        if (hdr)
            mPending.mHdr = settings.mHdr;
        if (indirect)
            mPending.mIndirectLighting = settings.mIndirectLighting;
        if (bounceRays)
            mPending.mBounceRays = settings.mBounceRays;

        // **Said as the run line says them**, so the frame times after it read against what drew them. The light
        // whole where either of its settings moved: a count of bounce rays traces nothing with the light off.
        std::string changes;
        const auto add = [&changes](const std::string& change) { changes += (changes.empty() ? "" : ", ") + change; };
        if (indirect || bounceRays)
            add(describeIndirectLight(settings.mIndirectLighting, settings.mBounceRays));
        if (reach)
            add(describeReach(settings.mMirror.mReach));
        if (anisotropy)
            add(describeAnisotropy(settings.mAnisotropy));
        if (gamma)
            add(describeGamma(settings.mGamma));
        if (hdr)
            add(describeHdr(settings.mHdr));
        if (!changes.empty())
            Log(Debug::Info) << "Ray tracing settings changed: " << changes;

        return reach ? std::optional(settings.mMirror.mReach) : std::nullopt;
    }

    void FrameSettings::apply(Rtx::Renderer& renderer, const std::optional<Rtx::Upscale> stopUpscale)
    {
        if (const Rtx::Upscale wanted = stopUpscale.value_or(mUpscale); wanted != renderer.getProfile().mUpscale)
            renderer.setUpscale(wanted);

        const Pending pending = std::exchange(mPending, Pending{});
        if (pending.mVerticalSync.has_value())
            renderer.setVerticalSync(*pending.mVerticalSync);
        if (pending.mAnisotropy.has_value())
            renderer.setAnisotropy(*pending.mAnisotropy);
        if (pending.mGamma.has_value())
            renderer.setGamma(*pending.mGamma);
        if (pending.mHdr.has_value())
            renderer.setHdr(*pending.mHdr);
        if (pending.mIndirectLighting.has_value())
            renderer.setIndirectLighting(*pending.mIndirectLighting);
        if (pending.mBounceRays.has_value())
            renderer.setBounceRays(*pending.mBounceRays);
    }
}
