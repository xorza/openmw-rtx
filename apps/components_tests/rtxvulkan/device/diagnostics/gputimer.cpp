#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>

#include <gtest/gtest.h>

#include <osg/Matrixf>
#include <osg/Vec2d>
#include <osg/Vec3f>
#include <volk.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/rendererprobe.hpp>
#include <apps/components_tests/rtxvulkan/support/device/scenestander.hpp>
#include <components/rtx/common/asserts.hpp>
#include <components/rtx/common/clock.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/vulkanrenderer.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint32_t sSize = 64;

        /// A square across the view, far enough away to fill the frame.
        const std::array<osg::Vec3f, 4> sWallCorners{
            osg::Vec3f(-500.0f, 200.0f, -500.0f),
            osg::Vec3f(500.0f, 200.0f, -500.0f),
            osg::Vec3f(500.0f, 200.0f, 500.0f),
            osg::Vec3f(-500.0f, 200.0f, 500.0f),
        };

        /// That wall, on its own, as a scene.
        SceneDesc wall(SceneIdentities& identities)
        {
            SceneDesc scene(identities);
            Testing::addQuad(scene, sWallCorners);

            return scene;
        }

        /// The wall over a sheet of water, which is what makes a scene one the ripple field is
        /// stood for: the field is read where a ray meets water, so a scene with none stands none.
        SceneDesc wallOverWater(SceneIdentities& identities)
        {
            SceneDesc scene = wall(identities);
            Material water;
            water.mKind = MaterialKind::Water;
            Testing::addQuad(scene, Testing::sheetAt(1000.0f, -100.0f), scene.addMaterial(water));

            return scene;
        }

        bool reports(std::span<const GpuSpan> spans, FrameZone zone)
        {
            return std::any_of(spans.begin(), spans.end(), [&](const GpuSpan& span) { return span.mZone == zone; });
        }

        double totalOf(std::span<const GpuSpan> spans)
        {
            double sum = 0.0;
            for (const GpuSpan& span : spans)
                sum += span.mMs;

            return sum;
        }

        /// One frame's result and the wall clock around it.
        struct Drawn
        {
            std::uint32_t mHits = 0;
            /// From before the submit to after the wait: the whole of what the device did, and the
            /// CPU sat through, for this frame.
            double mWallMs = 0.0;
            GpuZones mGpu;
        };

        /// Draws one frame and waits for it, so what comes back is that frame's own report.
        Drawn draw(VulkanRenderer& renderer, Shaders::VisibilityConstants camera, double waterSeconds = 0.0,
            std::optional<ReconstructionRequest> reconstruction = std::nullopt)
        {
            camera.mWaterTime = splitSeconds(waterSeconds);
            const auto start = std::chrono::steady_clock::now();
            Testing::RendererProbe(renderer).traceFrame(camera, FrameOptions{ .mReconstruction = reconstruction },
                WorldOptions{ .mWaterSeconds = waterSeconds });
            const std::optional<FrameResult> result = renderer.finishFrame();
            const double wallMs = since(start, std::chrono::steady_clock::now());

            EXPECT_TRUE(result.has_value()) << "a frame was submitted and nothing came back";
            if (!result.has_value())
                return Drawn{};

            return Drawn{ .mHits = result->mHits, .mWallMs = wallMs, .mGpu = result->mGpu };
        }

        /// A frame accounts for its own device time, pass by pass.
        ///
        /// **The thing a wall clock around the submit cannot do.** One `renderFrame` is a trace, a wavelet,
        /// a composite and two tone passes, and the CPU sees one number. Asserted: each is measured
        /// separately, each is a real duration, and together they fit inside the submit that contained
        /// them, which says these are the device's clock and not something invented.
        struct RtxGpuTimerTest : Testing::RendererTest
        {
        };

        TEST_F(RtxGpuTimerTest, aFrameAccountsForItsOwnDeviceTimePassByPass)
        {
            SceneIdentities identities;
            mRenderer.resize(sSize, sSize);

            SceneDesc scene(identities);
            const PlacementIndex wallPlaced = Testing::addQuad(scene, sWallCorners);
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, {});

            const Shaders::VisibilityConstants camera
                = Testing::makeCamera(osg::Vec3f(), osg::Vec3f(0.0f, 100.0f, 0.0f), 60.0f, sSize, sSize, 10000.0f);

            // The hand-over that stood the wall's structure is the first frame's, which builds it and places the
            // world; the frame after it places nothing.
            std::ignore = draw(mRenderer, camera);
            const Drawn drawn = draw(mRenderer, camera);
            if (drawn.mGpu.spans().empty())
                GTEST_SKIP() << "this device cannot write timestamps";

            // The passes every frame records, whatever it is drawing. `filter` is here too — the
            // shared renderer does not upscale, so the wavelet runs — and is left out of the list
            // because a build without it is not a failure of this. The composite is not: the trace
            // composes a frame nothing filters, and the cascade's last level one it filters, so the
            // composite runs only to add a frame to a sum.
            for (const FrameZone pass : { FrameZone::Trace, FrameZone::Exposure, FrameZone::Glare, FrameZone::Tone })
                EXPECT_TRUE(reports(drawn.mGpu.spans(), pass)) << "no zone called " << sFrameZoneNames.name(pass);

            // **And the sea is not among them where the frame has none.** `makeCamera` names no
            // water, so nothing can sample the wave tiles and nothing should synthesise them; a
            // frame that does name a level pays for them once, before the trace — at a moment of
            // the water's clock no test of the shared renderer stood at, since tiles that already
            // hold a frame's moment are read as they stand (`WavePass::holds`).
            EXPECT_FALSE(reports(drawn.mGpu.spans(), FrameZone::Waves)) << "a dry frame synthesised the sea";

            Shaders::VisibilityConstants flooded = camera;
            flooded.mWaterLevel = 0.0f;
            constexpr double moment = 7919.25;
            const Drawn wet = draw(mRenderer, flooded, moment);
            EXPECT_TRUE(reports(wet.mGpu.spans(), FrameZone::Waves)) << "a frame with water in it synthesised no sea";
            EXPECT_EQ(wet.mGpu.spans().front().mZone, FrameZone::Waves)
                << "the sea was synthesised somewhere other than before the trace";
            EXPECT_FALSE(reports(draw(mRenderer, flooded, moment).mGpu.spans(), FrameZone::Waves))
                << "a second frame at the same moment synthesised the same sea again";

            // Each zone a duration, and a real one where it works every pixel: a stage dispatched over a list nothing
            // stands in is two timestamps with no work between them, as the layers' and the landing's are in a scene
            // of one wall under an open sky.
            std::array<double, sFrameZoneCount> spent{};
            for (const GpuSpan& span : drawn.mGpu.spans())
            {
                EXPECT_GE(span.mMs, 0.0) << sFrameZoneNames.name(span.mZone) << " ended before it began";
                EXPECT_LT(span.mMs, 1000.0)
                    << sFrameZoneNames.name(span.mZone) << " took a second, which is a clock read wrong";
                spent[static_cast<std::size_t>(span.mZone)] += span.mMs;
            }
            for (const FrameZone pass : { FrameZone::Trace, FrameZone::Direct, FrameZone::Exposure, FrameZone::Tone })
                EXPECT_GT(spent[static_cast<std::size_t>(pass)], 0.0)
                    << sFrameZoneNames.name(pass) << " took no time at all";

            // **The three stages timed as the direct light are one zone and not three**: the paint, the light and
            // the lamp lists, whose counters a zone a stage reported as the middle one's, the lamp lists'.
            EXPECT_EQ(std::ranges::count(drawn.mGpu.spans(), FrameZone::Direct, &GpuSpan::mZone), 1)
                << "the direct light's stages opened its zone once each";

            // **The containment check, which is what makes these numbers rather than noise.** Every
            // zone was recorded inside the submit `draw` waited out, and the zones do not overlap —
            // so their sum is device work the CPU also sat through, and the CPU also paid for the
            // submit itself.
            EXPECT_LT(totalOf(drawn.mGpu.spans()), drawn.mWallMs)
                << "the passes add up to more device time than the frame that held them took";

            // **A frame that placed the world says so, and one that did not, does not.** The
            // structure builds happen in submits of their own before the frame's, and the whole
            // point of carrying them in the same report is that they are the same frame's cost.
            EXPECT_FALSE(reports(drawn.mGpu.spans(), FrameZone::Tlas)) << "nothing was placed, so nothing was built";
            EXPECT_FALSE(reports(drawn.mGpu.spans(), FrameZone::Puffs))
                << "a frame no puff can be met in composited puffs over every pixel as it found it";

            // Moved, because a placement builds the top level only over rows that changed, and a
            // compaction changes them only on a driver whose tight copy is smaller: RADV's copy of
            // this wall is the 448 bytes it was built in.
            ASSERT_TRUE(scene.placements().move(
                wallPlaced, WorldTransform(osg::Matrixf::translate(0.0f, 50.0f, 0.0f)), Stander::Walk));
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            const Drawn placed = draw(mRenderer, camera);

            EXPECT_TRUE(reports(placed.mGpu.spans(), FrameZone::Tlas))
                << "the top level was rebuilt and went unmeasured";
            EXPECT_GT(placed.mGpu.spans().size(), drawn.mGpu.spans().size()) << "placing the world added no zone";

            // In the order the work was recorded, which is what lets a reader see the frame rather
            // than a bag of numbers: the tight copy of the wall `setScene` built, whose answer the
            // timeline says is readable by now, and then the top level over it. Nothing before
            // the copy, because a placement is what a frame opens with.
            const std::span<const GpuSpan> zones = placed.mGpu.spans();
            const auto compact = std::ranges::find(zones, FrameZone::Compact, &GpuSpan::mZone);
            const auto tlas = std::ranges::find(zones, FrameZone::Tlas, &GpuSpan::mZone);
            ASSERT_NE(tlas, zones.end());
            EXPECT_TRUE(compact == zones.end() || compact < tlas) << "the top level was built before the copy it names";
            EXPECT_EQ(zones.front().mZone, compact == zones.end() ? FrameZone::Tlas : FrameZone::Compact);

            // And the report does not accumulate: the frame after is its own again. Placed again
            // unchanged into the other frame's copy, which owes the rows the top level was built
            // over the frame before, so there is nothing to build.
            scene.placements().advance();
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            const Drawn after = draw(mRenderer, camera);
            EXPECT_EQ(after.mGpu.spans().size(), drawn.mGpu.spans().size())
                << "last frame's zones were carried into this one";
            EXPECT_FALSE(reports(after.mGpu.spans(), FrameZone::Tlas))
                << "the top level was built again over the rows it was built over the frame before";

            // **A cell arriving says so too, and that is the frame worth having a figure for.** Its
            // meshes' structures are recorded ahead of the placement and ride its submit, so without a
            // bracket of their own they are device time the frame's fence carries and no zone accounts
            // for.
            // A wall nearer than the first, a mesh of its own: one geometry is one mesh (`SceneDesc::addMesh`).
            const std::array<osg::Vec3f, 4> nearer{ osg::Vec3f(-500.0f, 150.0f, -500.0f),
                osg::Vec3f(500.0f, 150.0f, -500.0f), osg::Vec3f(500.0f, 150.0f, 500.0f),
                osg::Vec3f(-500.0f, 150.0f, 500.0f) };
            Testing::addQuad(scene, nearer);

            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, {});
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            const Drawn arrived = draw(mRenderer, camera);

            EXPECT_TRUE(reports(arrived.mGpu.spans(), FrameZone::Blas))
                << "a mesh arrived and its structure was built unmeasured";

            // First, because the builds run before the top level that names what they built, and a
            // duration rather than a bracket that closed on itself.
            EXPECT_EQ(arrived.mGpu.spans().front().mZone, FrameZone::Blas);
            EXPECT_GT(arrived.mGpu.spans().front().mMs, 0.0) << "the arrival's builds took no time at all";

            // And only on the frame the arrival landed in.
            const Drawn settled = draw(mRenderer, camera);
            EXPECT_FALSE(reports(settled.mGpu.spans(), FrameZone::Blas)) << "nothing arrived, so nothing was built";

            // **And what a texture that arrives is made with**: a normal map's spread, in a zone of its
            // own on the frame it arrives in, and no bake, which no sprite asked for. A colour is made
            // with nothing on the device.
            Testing::TestTexture colour;
            Testing::paintLevels(colour, 16, 16, 5, "colour");
            colour.mData.mSlot = scene.textures().add(VFS::Path::NormalizedView("textures/colour.dds"));
            Testing::TestTexture normals;
            Testing::paintLevels(normals, 16, 16, 5, "normals");
            normals.mData.mEncoding = TextureEncoding::Normal;
            normals.mData.mSlot = scene.textures().add(VFS::Path::NormalizedView("textures/normals_n.dds"));
            const std::array textures{ colour.mData, normals.mData };
            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, textures);
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            const Drawn textured = draw(mRenderer, camera);
            EXPECT_TRUE(reports(textured.mGpu.spans(), FrameZone::Spread)) << "a normal map's spread unmeasured";
            EXPECT_FALSE(reports(textured.mGpu.spans(), FrameZone::Bake)) << "a bake no sprite asked for";
            EXPECT_FALSE(reports(draw(mRenderer, camera).mGpu.spans(), FrameZone::Spread))
                << "nothing arrived, so nothing was made";

            // **A structure that arrives builds the top level though no row moved**: a slot handed
            // out again can land its new structure at an address a buried one gave back, under rows
            // the same to the byte. A mesh nothing places is that arrival with no row at all.
            scene.placements().advance();
            scene.clearArrivals();
            Testing::addQuadMesh(scene);
            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, {});
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            const Drawn unplaced = draw(mRenderer, camera);
            EXPECT_TRUE(reports(unplaced.mGpu.spans(), FrameZone::Blas));
            EXPECT_TRUE(reports(unplaced.mGpu.spans(), FrameZone::Tlas))
                << "a structure arrived and the top level kept the bounds of what stood before";

            // **A denoised frame runs every pass of the bounce**: the denoisers' stages, the temporal
            // passes and the clamps, and each of the wavelet's levels open a zone, in that order — the
            // shadow filter's levels between the clamps and the wavelet, where a source lights.
            ReconstructionRequest filtered = mRenderer.getProfile().mReconstruction;
            filtered.mDenoise = true;
            const Drawn traced = draw(mRenderer, camera, 0.0, filtered);
            EXPECT_FALSE(reports(traced.mGpu.spans(), FrameZone::Composite))
                << "a denoised frame nothing sums was composed in a pass of its own, after its cascade";
            const std::span<const GpuSpan> stages = traced.mGpu.spans();
            const auto stageAt = [&](FrameZone zone) { return std::ranges::find(stages, zone, &GpuSpan::mZone); };
            for (const FrameZone pass : { FrameZone::Temporal, FrameZone::Clamp, FrameZone::Filter0, FrameZone::Filter1,
                     FrameZone::Filter2, FrameZone::Filter3 })
                EXPECT_NE(stageAt(pass), stages.end()) << "no zone called " << sFrameZoneNames.name(pass);
            EXPECT_LT(stageAt(FrameZone::Temporal), stageAt(FrameZone::Clamp));
            EXPECT_LT(stageAt(FrameZone::Clamp), stageAt(FrameZone::Filter0));
            if (stageAt(FrameZone::Shadow) != stages.end())
            {
                EXPECT_LT(stageAt(FrameZone::Clamp), stageAt(FrameZone::Shadow));
                EXPECT_LT(stageAt(FrameZone::Shadow), stageAt(FrameZone::Filter0));
            }

            // **The ripple field is stood for a scene that holds water and stepped only where the
            // sky's clock has moved and something presses it**, before the sea reads it. The frame
            // the field is stood on steps nothing and reports no zone; a sixtieth on, the footfall
            // the scene holds is pressed and the step comes first of all, ahead of the sea.
            SceneDesc flooding = wallOverWater(identities);
            flooding.addRipple(RippleImpulse{ .mAt = osg::Vec2d(), .mSize = 12.0f });
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), flooding, {});

            Shaders::VisibilityConstants standing = flooded;
            standing.mWaterLevel = -100.0f;
            const Drawn stood = draw(mRenderer, standing);
            EXPECT_FALSE(reports(stood.mGpu.spans(), FrameZone::Ripples))
                << "a frame with no step due stepped the field";

            // Placed again, as the game places every frame: the stood frame spent what the setting
            // kept, on a clock that had not moved.
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), flooding);
            const Drawn stepped = draw(mRenderer, standing, 1.0 / 60.0);
            EXPECT_TRUE(reports(stepped.mGpu.spans(), FrameZone::Ripples))
                << "a sixtieth on, the field was not stepped";
            // First of the frame's own work: the placement's structures go ahead of it, and
            // placing the scene again compacts what setting it built. `static`, as MSVC made each naming of a
            // local `constexpr` array inside the lambda a copy of its own, so `find` never met `end`.
            static constexpr std::array sPlacement{ FrameZone::Blas, FrameZone::Compact, FrameZone::Refit,
                FrameZone::Tlas, FrameZone::Skin, FrameZone::Spread, FrameZone::Bake, FrameZone::Ground };
            const auto placement
                = [&](const GpuSpan& span) { return std::ranges::find(sPlacement, span.mZone) != sPlacement.end(); };
            const auto first = std::ranges::find_if_not(stepped.mGpu.spans(), placement);
            ASSERT_NE(first, stepped.mGpu.spans().end());
            EXPECT_EQ(first->mZone, FrameZone::Ripples) << "the field was stepped somewhere other than before the sea";

            // **A surface with no level is a sea as much as a level with no surface**, and the
            // trace samples the tiles wherever a ray meets the water: a frame that synthesised them
            // for the level alone left this one reading the tiles of whichever frame last had one.
            Shaders::VisibilityConstants dry = standing;
            dry.mWaterLevel = camera.mWaterLevel;
            const Drawn surfaced = draw(mRenderer, dry, 2.0 / 60.0);
            EXPECT_TRUE(reports(surfaced.mGpu.spans(), FrameZone::Waves))
                << "a water surface with no level synthesised no sea";
            EXPECT_TRUE(reports(surfaced.mGpu.spans(), FrameZone::Ripples))
                << "a water surface with no level stepped no field";
        }

        /// A device alone, because a death test's child stands its fixture again, and a renderer's
        /// is seconds of it.
        using RtxGpuTimerReadTest = Testing::DeviceTest;

        /// **A zone no submit wrote ends the process and names the zone**, where the read waited
        /// for it without end. Its queries reset on the device and the zone recorded into a buffer
        /// that is ended and never submitted: what a zone in a discarded batch leaves.
        TEST_F(RtxGpuTimerReadTest, aZoneNoSubmitWroteEndsTheProcessNamingIt)
        {
            const Device& device = *mHarness.mDevice;
            if (device.getLogical().getPhysicalDevice().getTimestampBits() == 0)
                GTEST_SKIP() << "this device cannot write timestamps";

            GpuTimer timer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), true);
            device.getPool().submitAndWait(
                [&](VkCommandBuffer commands) { vkCmdResetQueryPool(commands, timer.getQueryPool(), 0, 2); });

            timer.beginFrame();
            const LentCommands lent = device.getPool().lend(1);
            Recording never = device.getPool().begin(lent[0]);
            {
                const GpuZone timed(&timer, never.get(), FrameZone::Trace);
            }
            std::move(never).end();

            GpuZones zones;
            Testing::expectDies([&] { timer.resolve(zones); },
                "the GPU timer's trace zone was resolved before a submit wrote its timestamps");
        }

        /// **A timer made not to time writes no timestamp and reports no zone**, for a session
        /// nobody reads a report of (`RendererOptions::mReporting`): no query pool, and a zone recorded
        /// and submitted resolves to nothing. The same zone through a timer that times is one span.
        TEST_F(RtxGpuTimerReadTest, aTimerMadeNotToTimeReportsNoZone)
        {
            const Device& device = *mHarness.mDevice;
            const auto zonesOf = [&](bool timing) {
                GpuTimer timer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), timing);
                timer.beginFrame();
                device.getPool().submitAndWait(
                    [&](VkCommandBuffer commands) { const GpuZone timed(&timer, commands, FrameZone::Trace); });
                GpuZones zones;
                timer.resolve(zones);
                return zones.spans().size();
            };

            EXPECT_EQ(
                GpuTimer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), false).getQueryPool(),
                VK_NULL_HANDLE)
                << "a pool for a timer that never reads it";
            EXPECT_EQ(zonesOf(false), 0u) << "a timer made not to time reported a zone";
            if (device.getLogical().getPhysicalDevice().getTimestampBits() > 0)
            {
                EXPECT_EQ(zonesOf(true), 1u) << "a timer that times lost its zone";
            }
        }

        /// **A frame opens every zone as often as it states, and one opening more of any ends the process**
        /// (`frameOpensMax`): the frame's bound is their sum, so the fullest frame fills the pool and the next
        /// frame fills it again, and a zone opened once more is other work filed under its name, whose counters
        /// a report read as the zone's.
        TEST_F(RtxGpuTimerReadTest, aZoneOpenedMoreOftenThanItStatesDies)
        {
            const Device& device = *mHarness.mDevice;

            EXPECT_EQ(frameOpensMax(FrameZone::Direct), 1u);
            EXPECT_EQ(frameOpensMax(FrameZone::Tone), 2u) << "a summed run's second store";
            EXPECT_EQ(frameOpensMax(FrameZone::Tlas), 2u) << "a second placement";
            EXPECT_EQ(frameOpensMax(FrameZone::Landing), Shaders::MAX_BOUNCE_RAYS);
            EXPECT_EQ(
                sMaxGpuZones, static_cast<std::uint32_t>(sFrameZoneCount) + 8 + 1 + 2 * (Shaders::MAX_BOUNCE_RAYS - 1))
                << "every zone once, a placement's eight and the curve again, a ray's two a ray past the first";

            const auto openAll = [&](GpuTimer& timer, const VkCommandBuffer commands, const FrameZone again) {
                timer.beginFrame();
                for (std::size_t zone = 0; zone < sFrameZoneCount; ++zone)
                    for (std::uint32_t open = 0; open < frameOpensMax(static_cast<FrameZone>(zone)); ++open)
                        const GpuZone timed(&timer, commands, static_cast<FrameZone>(zone));
                if (again != FrameZone::Count)
                    const GpuZone timed(&timer, commands, again);
            };

            {
                GpuTimer timer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), false);
                const LentCommands lent = device.getPool().lend(1);
                Recording recording = device.getPool().begin(lent[0]);
                openAll(timer, recording.get(), FrameZone::Count);
                openAll(timer, recording.get(), FrameZone::Count);
                std::move(recording).end();
            }

            for (const FrameZone again : { FrameZone::Direct, FrameZone::Tone, FrameZone::Landing })
                Testing::expectAssertDies(
                    [&] {
                        GpuTimer timer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), false);
                        const LentCommands lent = device.getPool().lend(1);
                        Recording recording = device.getPool().begin(lent[0]);
                        openAll(timer, recording.get(), again);
                        std::move(recording).end();
                    },
                    std::format("the GPU timer's {} zone was opened more often in a frame than the zone states",
                        sFrameZoneNames.name(again)));
        }

        /// **Where asserts are off, the opening past a zone's count is left out of the report**, and the zones
        /// after it are filed as they come: `trace` twice and `direct` once resolve to `trace` and `direct`.
        TEST_F(RtxGpuTimerReadTest, anOpeningPastAZonesCountIsLeftOutWhereAssertsAreOff)
        {
            if constexpr (sAssertsOn)
                GTEST_SKIP() << "asserts are on, so the opening dies (`aZoneOpenedMoreOftenThanItStatesDies`)";

            const Device& device = *mHarness.mDevice;
            if (device.getLogical().getPhysicalDevice().getTimestampBits() == 0)
                GTEST_SKIP() << "this device cannot write timestamps";

            GpuTimer timer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), true);
            timer.beginFrame();
            device.getPool().submitAndWait([&](VkCommandBuffer commands) {
                for (const FrameZone zone : { FrameZone::Trace, FrameZone::Trace, FrameZone::Direct })
                    const GpuZone timed(&timer, commands, zone);
            });
            GpuZones zones;
            timer.resolve(zones);
            ASSERT_EQ(zones.spans().size(), 2u);
            EXPECT_EQ(zones.spans()[0].mZone, FrameZone::Trace);
            EXPECT_EQ(zones.spans()[1].mZone, FrameZone::Direct);
        }
    }
}
