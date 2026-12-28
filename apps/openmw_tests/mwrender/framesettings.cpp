#include <cstdint>
#include <optional>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/frame/framesettings.hpp>
#include <apps/openmw/mwrender/rtx/run/rtxsettings.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/nullrenderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtx/renderer/verticalsync.hpp>
#include <components/settings/categories.hpp>

namespace MWRender
{
    namespace
    {
        /// The null backend, counting the calls whose cost on a card is a rebuild, and keeping the sync, which its
        /// profile does not.
        class CountingBackend final : public Rtx::NullRenderer
        {
        public:
            CountingBackend()
                : NullRenderer(Rtx::RendererOptions{})
            {
            }

            void setUpscale(const Rtx::Upscale upscale) override
            {
                ++mUpscaled;
                NullRenderer::setUpscale(upscale);
            }

            void setAnisotropy(const std::uint32_t anisotropy) override
            {
                ++mAnisotropySet;
                NullRenderer::setAnisotropy(anisotropy);
            }

            void setVerticalSync(const Rtx::VerticalSync mode) override { mSync = mode; }

            std::uint32_t mUpscaled = 0;
            std::uint32_t mAnisotropySet = 0;
            std::optional<Rtx::VerticalSync> mSync;
        };

        /// Every value away from what a fresh backend stands at, so one taken unasked shows.
        RtxSettings moved()
        {
            RtxSettings settings;
            settings.mUpscale = Rtx::Upscale::Performance;
            settings.mIndirectLighting = false;
            settings.mBounceRays = 3;
            settings.mAnisotropy = 8;
            settings.mGamma = 1.5f;
            settings.mHdr = true;
            settings.mMirror.mReach = Rtx::LandReach{ .mCells = 6.0f, .mViewingDistance = 7168.0f };
            return settings;
        }

        /// What `changed` alone, taken off `moved`, leaves a fresh backend's profile at.
        Rtx::RenderProfile appliedOf(const Settings::CategorySettingVector& changed)
        {
            CountingBackend backend;
            FrameSettings settings(backend.getProfile().mUpscale);
            std::ignore = settings.take(changed, moved(), Rtx::UpscalerChoice::Fsr);
            settings.apply(backend, std::nullopt);
            return backend.getProfile();
        }

        /// **Each setting the menu names moves its own value and no other**: every one of the six taken alone, held
        /// against a backend nothing moved.
        TEST(RtxFrameSettingsTest, eachSettingNamedMovesItsOwnValueAlone)
        {
            const Rtx::RenderProfile fresh = Rtx::NullRenderer(Rtx::RendererOptions{}).getProfile();
            const auto held = [&](const Rtx::RenderProfile& profile, const Rtx::Upscale upscale, const bool indirect,
                                  const std::uint32_t rays, const std::uint32_t anisotropy, const float gamma,
                                  const bool hdr = false) {
                EXPECT_EQ(profile.mUpscale, upscale);
                EXPECT_EQ(profile.mReconstruction.mSampling.mIndirect, indirect);
                EXPECT_EQ(profile.mReconstruction.mSampling.mBounceRays, rays);
                EXPECT_EQ(profile.mAnisotropy, anisotropy);
                EXPECT_EQ(profile.mGamma, gamma);
                EXPECT_EQ(profile.mHdr, hdr);
            };
            const Rtx::Upscale upscale = fresh.mUpscale;
            const bool indirect = fresh.mReconstruction.mSampling.mIndirect;
            const std::uint32_t rays = fresh.mReconstruction.mSampling.mBounceRays;
            ASSERT_NE(upscale, Rtx::Upscale::Performance);
            ASSERT_TRUE(indirect);
            ASSERT_NE(rays, 3u);
            ASSERT_NE(fresh.mAnisotropy, 8u);
            ASSERT_NE(fresh.mGamma, 1.5f);
            ASSERT_FALSE(fresh.mHdr);

            const std::uint32_t anisotropy = fresh.mAnisotropy;
            const float gamma = fresh.mGamma;
            held(appliedOf({ { "RTX", "upscale" } }), Rtx::Upscale::Performance, indirect, rays, anisotropy, gamma);
            held(appliedOf({ { "RTX", "indirect lighting" } }), upscale, false, rays, anisotropy, gamma);
            held(appliedOf({ { "RTX", "bounce rays" } }), upscale, indirect, 3, anisotropy, gamma);
            held(appliedOf({ { "General", "anisotropy" } }), upscale, indirect, rays, 8, gamma);
            held(appliedOf({ { "Video", "gamma" } }), upscale, indirect, rays, anisotropy, 1.5f);
            held(appliedOf({ { "RTX", "hdr" } }), upscale, indirect, rays, anisotropy, gamma, true);
            held(appliedOf({ { "RTX", "upscaler" }, { "Video", "field of view" } }), upscale, indirect, rays,
                anisotropy, gamma);
        }

        /// **The reach is the mirror's, handed back where either of its two settings moved** and nothing where neither
        /// did.
        TEST(RtxFrameSettingsTest, theReachIsHandedBackWhereEitherOfItsSettingsMoved)
        {
            FrameSettings settings(Rtx::Upscale::Off);
            const std::optional<Rtx::LandReach> reach = moved().mMirror.mReach;
            EXPECT_EQ(settings.take({ { "RTX", "distant land cells" } }, moved(), Rtx::UpscalerChoice::Fsr), reach);
            EXPECT_EQ(settings.take({ { "Camera", "viewing distance" } }, moved(), Rtx::UpscalerChoice::Fsr), reach);
            EXPECT_EQ(settings.take({ { "Video", "gamma" } }, moved(), Rtx::UpscalerChoice::Fsr), std::nullopt);
        }

        /// **A mode moves under the upscaler the renderer was made with and waits under none**, and a stop's own is set
        /// for as long as the stop asks it: the settings' stands again after, and one that already stands rebuilds
        /// nothing.
        TEST(RtxFrameSettingsTest, aModeWaitsUnderNoUpscalerAndAStopsOwnIsSetAside)
        {
            CountingBackend backend;
            FrameSettings settings(Rtx::Upscale::Off);
            ASSERT_EQ(backend.getProfile().mUpscale, Rtx::Upscale::Off);

            std::ignore = settings.take({ { "RTX", "upscale" } }, moved(), Rtx::UpscalerChoice::Off);
            settings.apply(backend, std::nullopt);
            EXPECT_EQ(backend.mUpscaled, 0u);

            std::ignore = settings.take({ { "RTX", "upscale" } }, moved(), Rtx::UpscalerChoice::Fsr);
            settings.apply(backend, Rtx::Upscale::Quality);
            EXPECT_EQ(backend.getProfile().mUpscale, Rtx::Upscale::Quality);
            settings.apply(backend, std::nullopt);
            EXPECT_EQ(backend.getProfile().mUpscale, Rtx::Upscale::Performance);
            settings.apply(backend, std::nullopt);
            EXPECT_EQ(backend.mUpscaled, 2u) << "a mode that stands was set again";
        }

        /// **What the menu moved is set once**, at the next frame, and not again at the one after; the sync with it.
        TEST(RtxFrameSettingsTest, whatTheMenuMovedIsSetOnce)
        {
            CountingBackend backend;
            FrameSettings settings(Rtx::Upscale::Off);
            settings.setVerticalSync(Rtx::VerticalSync::Adaptive);
            std::ignore = settings.take({ { "General", "anisotropy" } }, moved(), Rtx::UpscalerChoice::Fsr);
            EXPECT_EQ(backend.mAnisotropySet, 0u);
            EXPECT_EQ(backend.mSync, std::nullopt);

            settings.apply(backend, std::nullopt);
            EXPECT_EQ(backend.mAnisotropySet, 1u);
            EXPECT_EQ(backend.mSync, Rtx::VerticalSync::Adaptive);

            backend.mSync.reset();
            settings.apply(backend, std::nullopt);
            EXPECT_EQ(backend.mAnisotropySet, 1u);
            EXPECT_EQ(backend.mSync, std::nullopt);
        }
    }
}
