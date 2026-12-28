#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <osg/Vec3f>
#include <volk.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/readback.hpp>
#include <apps/components_tests/rtxvulkan/support/device/rendererprobe.hpp>
#include <apps/components_tests/rtxvulkan/support/device/scenestander.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtx/renderer/verticalsync.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/bringup/instance.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/validation.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/gui/guidrawer.hpp>
#include <components/rtxvulkan/present/hdrdisplay.hpp>
#include <components/rtxvulkan/present/presenter.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>
#include <components/rtxvulkan/present/surface.hpp>
#include <components/rtxvulkan/present/swapchain.hpp>
#include <components/rtxvulkan/vulkanrenderer.hpp>

namespace Rtx::Testing
{
    /// A surface that offers no HDR10 while this stands.
    class SurfaceProbe
    {
    public:
        explicit SurfaceProbe(Surface& surface)
            : mSurface(surface)
        {
            sOffered = std::exchange(surface.mGetFormats, &SurfaceProbe::offeredWithoutHdr10);
        }

        ~SurfaceProbe() { mSurface.mGetFormats = std::exchange(sOffered, nullptr); }

        SurfaceProbe(const SurfaceProbe&) = delete;
        SurfaceProbe& operator=(const SurfaceProbe&) = delete;

    private:
        static VKAPI_ATTR VkResult VKAPI_CALL offeredWithoutHdr10(
            VkPhysicalDevice device, VkSurfaceKHR surface, std::uint32_t* count, VkSurfaceFormatKHR* into)
        {
            std::uint32_t offered = 0;
            if (const VkResult asked = sOffered(device, surface, &offered, nullptr); asked != VK_SUCCESS)
                return asked;
            std::vector<VkSurfaceFormatKHR> formats(offered);
            if (const VkResult asked = sOffered(device, surface, &offered, formats.data()); asked != VK_SUCCESS)
                return asked;
            std::erase_if(formats,
                [](const VkSurfaceFormatKHR& format) { return format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT; });

            if (into != nullptr)
                std::copy_n(formats.begin(), std::min<std::size_t>(*count, formats.size()), into);
            *count = static_cast<std::uint32_t>(formats.size());
            return VK_SUCCESS;
        }

        /// The driver's own, which a Vulkan function pointer has nowhere else to carry.
        static inline PFN_vkGetPhysicalDeviceSurfaceFormatsKHR sOffered = nullptr;

        Surface& mSurface;
    };
}

namespace Rtx
{
    namespace
    {
        /// SDL's video on the session's display, and a hidden window on it; why SDL started none,
        /// kept as it said it, before a later call says something else.
        struct HiddenWindow
        {
            HiddenWindow()
            {
                mStarted = SDL_InitSubSystem(SDL_INIT_VIDEO);
                if (mStarted)
                    mWindow = SDL_CreateWindow("presenter", 64, 32, SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN);
                else
                    mWhyNot = SDL_GetError();
            }

            ~HiddenWindow()
            {
                if (mWindow != nullptr)
                    SDL_DestroyWindow(mWindow);
                if (mStarted)
                    SDL_QuitSubSystem(SDL_INIT_VIDEO);
            }

            HiddenWindow(const HiddenWindow&) = delete;
            HiddenWindow& operator=(const HiddenWindow&) = delete;

            bool mStarted = false;
            SDL_Window* mWindow = nullptr;
            std::string mWhyNot;
        };

        /// A device of its own on `window`, on an instance with the window system's extensions, which the shared
        /// harness's headless instance has none of, and the window's surface for a presenter to take. Pinned: the
        /// surface and the device hold the instance.
        struct PresentingDevice
        {
            explicit PresentingDevice(SDL_Window* window)
                : mInstance(std::make_unique<Instance>(
                      Testing::describeValidation(Testing::Validation::Validated), Surface::getInstanceExtensions()))
                , mSurface(std::make_unique<Surface>(*mInstance, window))
                , mDevice(std::make_unique<Device>(*mInstance,
                      PhysicalDevice::select(mInstance->getHandle(),
                          [&](VkPhysicalDevice physical, std::uint32_t family) {
                              return mSurface->supports(physical, family).value_or(false);
                          }),
                      Testing::getCensusShaders(), Testing::getPipelineCacheSpec(), DeviceReport{}))
            {
            }

            PresentingDevice(const PresentingDevice&) = delete;
            PresentingDevice& operator=(const PresentingDevice&) = delete;
            ~PresentingDevice() = default;

            std::unique_ptr<Instance> mInstance;
            std::unique_ptr<Surface> mSurface;
            std::unique_ptr<Device> mDevice;
        };

        /// A hidden window to present to, **on the session's display, and skipped without one**
        /// (`Platform::Process::showsADesktop`): NVIDIA's driver presents nothing to a `VK_EXT_headless_surface`
        /// surface, so SDL's offscreen video gives no swapchain to test on every card. A window SDL refuses on a
        /// display it did start is a failure. The device is the test's own to make: a death test makes it inside its
        /// statement, as a death test's child runs the test again from its start, which Windows cannot fork past, so a
        /// device made ahead of the statement is made twice.
        class RtxPresenterDeathTest : public ::testing::Test
        {
        protected:
            void SetUp() override
            {
                if (!mVideo.mStarted)
                    GTEST_SKIP() << "no display to open the test's window on: " << mVideo.mWhyNot;
                if (!Platform::Process::showsADesktop())
                    GTEST_SKIP() << "the session shows no desktop to present to: a service's, as SSH's is";
                ASSERT_NE(mVideo.mWindow, nullptr) << SDL_GetError();
            }

            HiddenWindow mVideo;
        };

        /// A presenting device on the hidden window, made ahead of the test.
        class RtxPresenterTest : public RtxPresenterDeathTest
        {
        protected:
            void SetUp() override
            {
                RtxPresenterDeathTest::SetUp();
                if (IsSkipped() || HasFatalFailure())
                    return;
                mPresenting.emplace(mVideo.mWindow);
            }

            void TearDown() override
            {
                if (!mPresenting.has_value())
                    return;
                mPresenting->mDevice->getPool().waitIdle();
                if (ValidationLog* log = mPresenting->mInstance->getValidationLog(); log != nullptr)
                {
                    std::vector<std::string> raised;
                    log->takeErrorsOnThisThread(raised);
                    for (const std::string& error : raised)
                        ADD_FAILURE() << "validation error: " << error;
                }
            }

            std::optional<PresentingDevice> mPresenting;
        };

        /// **A lost surface is made again from the window, and the frames go on**: a present after the rebuild leaves
        /// nothing to remake, and a loss after it is a loss like the first. The handle is not compared: a surface made
        /// after the old one went can take its address.
        TEST_F(RtxPresenterTest, aLostSurfaceIsMadeAgainAndTheFramesGoOn)
        {
            const VkExtent2D extent{ 64, 32 };
            PresentTarget target;
            target.resize(*mPresenting->mDevice, extent, PictureRange::Sdr);
            Presenter presenter(
                *mPresenting->mDevice, std::move(mPresenting->mSurface), mVideo.mWindow, VerticalSync::Off, false);
            const auto show
                = [&] { return presenter.present(target.getShown(), PresentTarget::sResting, [](VkCommandBuffer) {}); };

            std::ignore = show();
            std::ignore = show();
            EXPECT_FALSE(presenter.wantsResize(extent));

            for (std::int32_t loss = 0; loss < 2; ++loss)
            {
                presenter.surfaceLost();
                EXPECT_TRUE(presenter.wantsResize(extent)) << "a lost surface asks for its rebuild";
                EXPECT_FALSE(show()) << "a frame took an image from a lost surface";
                EXPECT_TRUE(presenter.wantsResize(extent)) << "a frame took nothing from a lost surface";

                // A setting changed while the surface is lost rebuilds nothing, and the rebuild that
                // makes the surface again takes it: setting it back is then a change of mode.
                bool drained = false;
                EXPECT_FALSE(presenter.setVerticalSync(VerticalSync::On, [&] { drained = true; }));
                EXPECT_FALSE(drained);

                presenter.rebuild(extent);
                EXPECT_TRUE(presenter.setVerticalSync(VerticalSync::Off, [&] { drained = true; }));
                EXPECT_TRUE(drained);
                EXPECT_FALSE(presenter.wantsResize(extent));
                std::ignore = show();
                std::ignore = show();
                EXPECT_FALSE(presenter.wantsResize(extent)) << "a present on the new surface was refused";
            }
        }

        /// **An interface taken is submitted whether or not its present takes an image** (GitHub issue 94): on a
        /// lost surface, which takes none, 300 frames each leave nothing deferred and no draw unrecorded, past the 256
        /// batches the pool lets wait for a submit, and the ring stands at two staging blocks, a frame's and the one
        /// before it, where each frame left one more. On the surface made again the frames go on the same, whichever
        /// way the hidden window's acquire answers.
        TEST_F(RtxPresenterTest, anInterfaceTakenIsSubmittedWhereItsPresentTakesNoImage)
        {
            const VkExtent2D extent{ 64, 32 };
            const Device& device = *mPresenting->mDevice;
            PresentTarget target;
            target.resize(device, extent, PictureRange::Sdr);
            Presenter presenter(device, std::move(mPresenting->mSurface), mVideo.mWindow, VerticalSync::Off, false);
            GuiDrawer gui(device);
            gui.drawInto(PresentTarget::formatOf(PictureRange::Sdr));
            const CommandPool& pool = device.getPool();
            const auto frame = [&] {
                gui.prepare({}, {});
                gui.present(presenter, target.getPicture(), target.getShown());
                EXPECT_FALSE(pool.hasDeferred());
                EXPECT_FALSE(gui.isPrepared());
            };
            ASSERT_EQ(pool.getStaging().getBlockCount(), 0u);

            presenter.surfaceLost();
            for (std::int32_t at = 0; at < 300; ++at)
                frame();
            EXPECT_EQ(pool.getStaging().getBlockCount(), 2u);

            presenter.rebuild(extent);
            for (std::int32_t at = 0; at < 4; ++at)
                frame();
            EXPECT_EQ(pool.getStaging().getBlockCount(), 2u);
        }

        /// **A surface lost again before a frame showed on the one made after it ends the process**, where a rebuild
        /// each frame would hold the game in a stall.
        TEST_F(RtxPresenterDeathTest, aSurfaceLostAgainBeforeAFrameShowedEndsTheProcess)
        {
            Testing::expectDies(
                [&] {
                    PresentingDevice presenting(mVideo.mWindow);
                    Presenter presenter(
                        *presenting.mDevice, std::move(presenting.mSurface), mVideo.mWindow, VerticalSync::Off, false);
                    presenter.surfaceLost();
                    presenter.rebuild(VkExtent2D{ 64, 32 });
                    presenter.surfaceLost();
                },
                "the window's surface was lost again before a frame was shown on the one made after it");
        }

        /// **A suboptimal present rebuilds once an extent, and is shown as it is after that**: a
        /// driver that answers suboptimal on a fresh swapchain would rebuild on every frame. A new
        /// extent is a new chance, and the rebuild it asks is owed once more.
        TEST_F(RtxPresenterTest, aSuboptimalPresentRebuildsOnceAnExtent)
        {
            const VkExtent2D extent{ 64, 32 };
            const VkExtent2D wider{ 96, 32 };
            PresentTarget target;
            target.resize(*mPresenting->mDevice, extent, PictureRange::Sdr);
            Presenter presenter(
                *mPresenting->mDevice, std::move(mPresenting->mSurface), mVideo.mWindow, VerticalSync::Off, false);
            std::ignore = presenter.present(target.getShown(), PresentTarget::sResting, [](VkCommandBuffer) {});
            EXPECT_FALSE(presenter.wantsResize(extent));

            presenter.suboptimal();
            EXPECT_TRUE(presenter.wantsResize(extent)) << "the first suboptimal present asks for a rebuild";
            presenter.rebuild(extent);
            presenter.suboptimal();
            EXPECT_FALSE(presenter.wantsResize(extent)) << "a suboptimal present after the rebuild rebuilt again";
            presenter.suboptimal();
            EXPECT_FALSE(presenter.wantsResize(extent));

            presenter.rebuild(wider);
            presenter.suboptimal();
            EXPECT_TRUE(presenter.wantsResize(wider)) << "a new extent owes its own rebuild";
        }

        /// **Under FIFO a frame waits for the present two before it** (`Swapchain::awaitLatency`): each present
        /// carries the next id and the wait names one the swapchain was given, which validation holds. Which present
        /// a frame waits for, and that it waits for each once, is `PresentIds`' own test: a wait the hidden window
        /// never answers runs its whole patience, so no clock here tells one wait from two. A card that cannot wait
        /// for a present, as a low-end AMD integrated GPU under AMD's Windows driver cannot, waits for none, and its
        /// frames go on.
        TEST_F(RtxPresenterTest, aFrameUnderFifoWaitsForThePresentTwoBeforeIt)
        {
            const VkExtent2D extent{ 64, 32 };
            PresentTarget target;
            target.resize(*mPresenting->mDevice, extent, PictureRange::Sdr);
            Presenter presenter(
                *mPresenting->mDevice, std::move(mPresenting->mSurface), mVideo.mWindow, VerticalSync::On, false);

            constexpr std::int32_t frames = 4;
            // Every other frame left where the blit reads it, as the interface leaves it, which the
            // blit then takes with no barrier of its own: validation holds both to their uses.
            for (std::int32_t frame = 0; frame < frames; ++frame)
            {
                presenter.awaitLatency();
                const Image& shown = target.getShown();
                if (frame % 2 == 0)
                    std::ignore = presenter.present(shown, PresentTarget::sResting, [](VkCommandBuffer) {});
                else
                    std::ignore = presenter.present(shown, Use::sBlitRead, [&](VkCommandBuffer commands) {
                        shown.transition(commands, PresentTarget::sResting, Use::sBlitRead);
                    });
            }
            presenter.awaitLatency();
        }

        /// **HDR is asked for and followed on the display the window stands on**, whichever that is here: presented in
        /// HDR10 only where it is asked and offered, a change of it rebuilding once and draining first, and the same
        /// ask after it nothing. A frame goes out either way, in the range the presenter says, under validation.
        TEST_F(RtxPresenterTest, hdrIsFollowedWhereItIsAskedAndOffered)
        {
            const VkExtent2D extent{ 64, 32 };
            const Device& device = *mPresenting->mDevice;
            Presenter presenter(device, std::move(mPresenting->mSurface), mVideo.mWindow, VerticalSync::Off, false);
            EXPECT_FALSE(presenter.getHdr().has_value()) << "HDR nobody asked for";

            GuiDrawer gui(device);
            PresentTarget target;
            for (const bool asked : { true, false, true })
            {
                std::uint32_t drains = 0;
                const auto follow = [&] {
                    presenter.followDisplay(asked, [&] {
                        ++drains;
                        device.getPool().waitIdle();
                    });
                };
                follow();
                const bool shown = asked && presenter.offersHdr();
                EXPECT_EQ(presenter.getHdr().has_value(), shown);
                EXPECT_EQ(drains, presenter.offersHdr() ? 1u : 0u);
                follow();
                EXPECT_EQ(drains, presenter.offersHdr() ? 1u : 0u) << "the same ask rebuilt again";

                const PictureRange range = shown ? PictureRange::Hdr : PictureRange::Sdr;
                device.getPool().waitIdle();
                target.resize(device, extent, range);
                gui.drawInto(PresentTarget::formatOf(range));
                for (std::int32_t frame = 0; frame < 3; ++frame)
                {
                    gui.prepare({}, {});
                    gui.present(presenter, target.getPicture(), target.getShown());
                }
            }
            device.getPool().waitIdle();
        }

        /// **A rebuild takes what the surface offers then**: HDR10 gone from it, as a system's HDR switch turned off
        /// takes it away, the swapchain made again is sRGB's and says so, where one made in the format it had would be
        /// refused.
        TEST_F(RtxPresenterTest, aRebuildTakesWhatTheSurfaceStillOffers)
        {
            const VkExtent2D extent{ 64, 32 };
            Surface& surface = *mPresenting->mSurface;
            const HdrDisplay display{ .mWhiteNits = 203.0f, .mHeadroom = 2.0f };
            Swapchain swapchain(*mPresenting->mDevice, surface, extent, VerticalSync::Off, display);
            if (!swapchain.offersHdr())
                GTEST_SKIP() << "the window's surface takes no HDR10";
            ASSERT_EQ(swapchain.getHdr(), display);

            {
                const Testing::SurfaceProbe withheld(surface);
                ASSERT_TRUE(swapchain.recreate(extent));
                EXPECT_FALSE(swapchain.offersHdr());
                EXPECT_FALSE(swapchain.getHdr().has_value()) << "made again in a format the surface takes no more";
            }

            ASSERT_TRUE(swapchain.recreate(extent));
            EXPECT_TRUE(swapchain.offersHdr());
            EXPECT_FALSE(swapchain.getHdr().has_value()) << "HDR come back unasked";
            EXPECT_TRUE(swapchain.setHdr(display));
        }

        /// **HDR switched while the frames run makes the renderer's targets again in its range**, where the display
        /// offers it, and leaves them where it does not. A lamp's glow then stands over white in the picture, and
        /// what the host reads is SDR's picture either way, to a byte. Asked from the start, the first targets are
        /// already made in it.
        TEST_F(RtxPresenterDeathTest, aRendererFollowsTheSettingWhileItRuns)
        {
            const VkExtent2D extent{ 64, 32 };
            RendererOptions options
                = Testing::describeRenderer(extent.width, extent.height, Testing::Validation::Validated);
            options.mWindow = mVideo.mWindow;
            options.mRun.mProfile.mHdr = true;
            options.mRun.mProfile.mSpecializeKernels = false;
            VulkanRenderer renderer(options);
            Testing::awaitKernels(renderer);
            Testing::RendererProbe probe(renderer);
            Testing::SceneStander stander(renderer);

            const auto owed = [&](const bool hdr) {
                return PresentTarget::formatOf(hdr && renderer.offersHdr() ? PictureRange::Hdr : PictureRange::Sdr);
            };
            EXPECT_EQ(probe.getPicture().getFormat(), owed(true));

            // A half decodes to 0.214, which `EMISSIVE_INTENSITY`, 8, makes a glow of 1.7 over the whole view.
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex wall = Testing::addMesh(
                scene, MeshArrays{ .mPositions = Testing::wallAt(200.0f), .mIndices = Testing::sQuadIndices });
            scene.addInstance(MeshInstance{ .mMesh = wall,
                .mMaterial
                = scene.addMaterial(Material{ .mEmissiveColour = osg::Vec3f(0.5f, 0.5f, 0.5f), .mTwoSided = true }) });
            stander.setScene(renderer, SceneSlot::world(), scene, {});
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(), osg::Vec3f(0.0f, 100.0f, 0.0f), 60.0f, extent.width, extent.height, 100000.0f);

            std::vector<std::vector<std::uint8_t>> read;
            for (const bool hdr : { false, true })
            {
                renderer.setHdr(hdr);
                EXPECT_EQ(probe.getPicture().getFormat(), owed(hdr)) << "HDR " << hdr;
                for (std::int32_t frame = 0; frame < 3; ++frame)
                {
                    renderer.showIn(extent.width, extent.height);
                    probe.traceFrame(camera, FrameOptions{});
                    renderer.drawGui({}, {});
                    renderer.presentFrame();
                    EXPECT_TRUE(renderer.finishFrame().has_value());
                }
                EXPECT_EQ(probe.getPicture().getFormat(), owed(hdr)) << "a settled frame moved the range";

                renderer.readPixels(read.emplace_back());
                if (owed(hdr) == PresentTarget::formatOf(PictureRange::Hdr))
                    EXPECT_GT(Testing::readHalves(probe.getDevice(), probe.getPicture())[0], 1.05f)
                        << "a glow held under white";
            }

            ASSERT_EQ(read[0].size(), std::size_t{ extent.width } * extent.height * 4);
            ASSERT_EQ(read[1].size(), read[0].size());
            EXPECT_GT(read[0][0], 230);
            EXPECT_LT(read[0][0], 255);
            for (std::size_t at = 0; at < read[0].size(); ++at)
                ASSERT_NEAR(read[1][at], read[0][at], 1) << "byte " << at;

            std::vector<std::string> errors;
            probe.takeValidationErrors(errors);
            for (const std::string& error : errors)
                ADD_FAILURE() << "validation error: " << error;
        }
    }
}
