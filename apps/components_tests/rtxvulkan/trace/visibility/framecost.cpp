#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Matrixf>
#include <osg/Vec3f>
#include <volk.h>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/rendererprobe.hpp>
#include <apps/components_tests/rtxvulkan/support/device/scenestander.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/renderer/slot.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/handles.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/rtxvulkan/texture/texturearrival.hpp>
#include <components/rtxvulkan/texture/texturepasses.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// Nothing here loads the validation layers, because they allocate and this is what counts allocations.
        /// The frame is measured through `getUnvalidatedRenderer`, which the fixture does not supply; the
        /// fixture supplies the raw device the texture array below is built on. Both are unvalidated for the
        /// reason `getUnvalidatedHarness` states with the number.
        struct RtxFrameCostTest : DeviceTest
        {
            RtxFrameCostTest()
                : DeviceTest(Validation::Unvalidated)
            {
            }
        };

        /// A warm renderer draws a still frame without going to the heap once.
        ///
        /// The concern is jitter and not throughput: at sixty frames a second one allocator stall is a dropped
        /// frame and an average hides it. Forbidden on the frame path: a `std::string` built, an unreserved
        /// vector grown, a `std::function` captured, a `make_unique`, or logging that did not compile out.
        ///
        /// Through `Rtx::Renderer` and not the passes it owns: a hand-assembled frame is a second copy of the
        /// frame path that could keep passing while the real one grew an allocating pass, and would leave out
        /// the fog volume, accumulator, wavelet, bloom, tone curve, exposure, the ring and `finishFrame`.
        ///
        /// Five shapes, because they light different code: a plain frame; a filtered one (the wavelet's levels
        /// and history); an accumulating one (the sum image); a body walking, the one thing the frame path
        /// computes rather than copies (a pose, a dispatch, a refit, a rebuild of what moved); and a storm
        /// thickening and thinning, every table a frame writes changing length below its warm-up high-water
        /// mark. The camera stands still through all five, which is what pins them. Warmed first, because the
        /// first of anything legitimately allocates (descriptor pools, driver caches, command buffer size).
        TEST_F(RtxFrameCostTest, aWarmRendererDrawsAStillFrameWithoutTheHeap)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr std::int32_t warmUpFrames = 16;
            constexpr std::int32_t measuredFrames = 32;

            // What a frame is allowed, and why. Zero is the claim; a constant rather than a literal
            // zero is so that a path which must allocate can be admitted deliberately, with the
            // number and the reason written down beside it.
            constexpr std::size_t budgetPerFrame = 0;

            VulkanRenderer& renderer = getUnvalidatedRenderer();

            // A wall to trace, and a second one behind it skinned to one bone so that there is a body
            // to pose.
            SceneDesc scene = makeWall(identities);
            const MeshIndex body
                = addOneBoneBody(scene, MeshArrays{ .mPositions = sWallQuad, .mIndices = sQuadIndices }).mMesh;
            scene.addInstance(MeshInstance{
                .mTransform = WorldTransform(osg::Matrixf::translate(0.0f, 100.0f, 0.0f)), .mMesh = body });
            poseByOneBone(scene, body, sWallQuad, osg::Matrixf::identity());
            const TextureIndex puff = scene.textures().add(VFS::Path::NormalizedView("puff.dds"));

            renderer.resize(size, size);
            Testing::standerOf(renderer).setScene(renderer, Rtx::SceneSlot::world(), scene, {});

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSun.mIrradiance = osg::Vec3f(2.0f, 2.0f, 2.0f);

            // The sampler's own frame, which advances across every leg: two legs handed the same one
            // would be two legs drawing one picture, and a renderer that noticed could skip work this
            // is measuring.
            std::uint32_t index = 0;
            float walked = 0.0f;

            // What the game's walk does to a body every frame: a new pose, placed. Its words in a scratch the walk
            // keeps, as the game's resolver keeps its own, so what a measured frame allocates is the renderer's.
            std::vector<PoseWord> words;
            const auto walk = [&] {
                walked += 1.0f;
                scene.clearPlacement();
                const osg::Matrixf bone = osg::Matrixf::translate(0.0f, walked, 0.0f);
                packRig(toGpuBone(osg::Matrixf::identity()), std::array{ toGpuBone(bone) }, words);
                scene.pose(body, words, reachUnder(sWallQuad, bone));
                Testing::standerOf(renderer).placeScene(renderer, Rtx::SceneSlot::world(), scene);
            };

            // Sixty-four sprites on the first frame and fewer on every one after, a different count
            // each: the warm-up sets the mark and the measured frames stay under it.
            constexpr std::uint32_t mostSprites = 64;
            std::uint32_t storm = 0;
            std::vector<Sprite> sprites;
            sprites.reserve(std::size_t{ 2 } * mostSprites);
            const auto rain = [&](std::uint32_t count) {
                sprites.clear();
                for (std::uint32_t at = 0; at < count; ++at)
                    sprites.push_back(Sprite{ .mPosition = osg::Vec3f(static_cast<float>(at) - 32.0f, 50.0f, 0.0f),
                        .mRadius = 2.0f,
                        .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                        .mAlpha = 0.5f });

                scene.clearPlacement();
                scene.addEmitter(sprites, EmitterSpec{ .mTexture = puff, .mBlend = BlendKind::Over });
                Testing::standerOf(renderer).placeScene(renderer, Rtx::SceneSlot::world(), scene);
            };
            const auto thicken = [&] { rain(mostSprites - storm++ % mostSprites); };

            const auto still = [] {};

            const auto measure = [&](const char* what, const FrameOptions& options, const auto& change) {
                const auto frame = [&] {
                    change();

                    camera.mFrame = index++;
                    RendererProbe(renderer).traceFrame(camera, options);
                    renderer.finishFrame();
                };

                for (std::int32_t i = 0; i < warmUpFrames; ++i)
                    frame();

                const std::size_t spent = Testing::allocationsIn([&] {
                    for (std::int32_t i = 0; i < measuredFrames; ++i)
                        frame();
                });

                EXPECT_LE(spent, budgetPerFrame * measuredFrames)
                    << what << ": " << spent << " allocations across " << measuredFrames << " frames";
            };

            measure(
                "a plain frame", FrameOptions{ .mReconstruction = ReconstructionRequest{ .mDenoise = false } }, still);
            measure("a filtered frame", FrameOptions{ .mReconstruction = ReconstructionRequest{ .mDenoise = true } },
                still);
            measure("an accumulating frame",
                FrameOptions{ .mAccumulate = 1, .mReconstruction = ReconstructionRequest{ .mDenoise = true } }, still);
            measure(
                "a body walking", FrameOptions{ .mReconstruction = ReconstructionRequest{ .mDenoise = true } }, walk);
            measure("a storm thickening and thinning",
                FrameOptions{ .mReconstruction = ReconstructionRequest{ .mDenoise = true } }, thicken);

            // **And one that keeps thickening, a new high every frame.** Past sixty-four every table
            // a frame writes doubles its room at the first new high, so the thirty-two highs from
            // ninety-seven to a hundred and twenty-eight are all inside it. A table grown to each
            // frame's exact size made itself again on every one of them.
            std::uint32_t rising = mostSprites;
            const auto rise = [&] {
                rain(++rising);
                camera.mFrame = index++;
                RendererProbe(renderer).traceFrame(camera, FrameOptions{});
                renderer.finishFrame();
            };
            for (std::int32_t i = 0; i < 32; ++i)
                rise();
            EXPECT_EQ(Testing::allocationsIn([&] {
                for (std::int32_t i = 0; i < 32; ++i)
                    rise();
            }),
                0u)
                << "a new high inside the room a doubling made";
            EXPECT_EQ(rising, 2 * mostSprites);

            // **And the read back, which the harness does every frame and the window does never.**
            // Warmed by one call, because the first sizes the caller's vector.
            std::vector<std::uint8_t> pixels;
            renderer.readPixels(pixels);

            EXPECT_EQ(Testing::allocationsIn([&] { renderer.readPixels(pixels); }), 0u)
                << "a second read back into the same vector";
        }

        /// What a frame records of the commands a trace's inputs and channels are stated by, counted by standing in
        /// for the loader's entry points while a `CountingCommands` lives. **The tallies are this file's statics**:
        /// an entry point is a C function that takes no user data, so what it counts into cannot be handed to it.
        struct Recorded
        {
            /// Pushes of set 0 and binds of the shared sets against the trace's two layouts, the stages' and the
            /// launches'.
            std::uint32_t mTracePushes = 0;
            std::uint32_t mTraceBinds = 0;

            /// Image barriers that name one of the watched images.
            std::uint32_t mWatchedBarriers = 0;

            /// Resets of a query pool recorded as commands.
            std::uint32_t mQueryResets = 0;
        };

        // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables): a C entry point's only reach.
        Recorded sRecorded;
        std::array<VkPipelineLayout, 2> sTraceLayouts{};
        std::span<const VkImage> sWatched;
        PFN_vkCmdPushDescriptorSet sPush = nullptr;
        PFN_vkCmdBindDescriptorSets sBindSets = nullptr;
        PFN_vkCmdPipelineBarrier2 sBarrier = nullptr;
        PFN_vkCmdResetQueryPool sResetQueries = nullptr;
        // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

        class CountingCommands
        {
        public:
            /// @param traceLayouts the trace's stages' and launches' layouts.
            /// @param watched the images whose barriers are counted, which outlive this.
            CountingCommands(
                const std::array<VkPipelineLayout, 2>& traceLayouts, const std::span<const VkImage> watched)
            {
                sRecorded = Recorded{};
                sTraceLayouts = traceLayouts;
                sWatched = watched;
                sPush = std::exchange(
                    vkCmdPushDescriptorSet,
                    +[](VkCommandBuffer commands, VkPipelineBindPoint point, VkPipelineLayout layout, std::uint32_t set,
                         std::uint32_t count, const VkWriteDescriptorSet* writes) {
                        if (std::ranges::find(sTraceLayouts, layout) != sTraceLayouts.end())
                            ++sRecorded.mTracePushes;
                        sPush(commands, point, layout, set, count, writes);
                    });
                sBindSets = std::exchange(
                    vkCmdBindDescriptorSets,
                    +[](VkCommandBuffer commands, VkPipelineBindPoint point, VkPipelineLayout layout,
                         std::uint32_t first, std::uint32_t count, const VkDescriptorSet* sets, std::uint32_t offsets,
                         const std::uint32_t* dynamic) {
                        if (std::ranges::find(sTraceLayouts, layout) != sTraceLayouts.end())
                            ++sRecorded.mTraceBinds;
                        sBindSets(commands, point, layout, first, count, sets, offsets, dynamic);
                    });
                sBarrier = std::exchange(
                    vkCmdPipelineBarrier2, +[](VkCommandBuffer commands, const VkDependencyInfo* dependency) {
                        for (const VkImageMemoryBarrier2& barrier :
                            std::span(dependency->pImageMemoryBarriers, dependency->imageMemoryBarrierCount))
                            if (std::ranges::find(sWatched, barrier.image) != sWatched.end())
                                ++sRecorded.mWatchedBarriers;
                        sBarrier(commands, dependency);
                    });
                sResetQueries = std::exchange(
                    vkCmdResetQueryPool,
                    +[](VkCommandBuffer commands, VkQueryPool pool, std::uint32_t first, std::uint32_t count) {
                        ++sRecorded.mQueryResets;
                        sResetQueries(commands, pool, first, count);
                    });
            }

            CountingCommands(const CountingCommands&) = delete;
            CountingCommands& operator=(const CountingCommands&) = delete;

            ~CountingCommands()
            {
                vkCmdPushDescriptorSet = sPush;
                vkCmdBindDescriptorSets = sBindSets;
                vkCmdPipelineBarrier2 = sBarrier;
                vkCmdResetQueryPool = sResetQueries;
                sWatched = {};
            }
        };

        /// **A warm frame states its trace's inputs twice and its channels' order by no barrier of theirs.** Set 0
        /// is pushed and the three shared sets bound once for the launches and once for the stages, however many
        /// stages the frame records, since every kernel of a bind point is made against the one layout
        /// (`TraceInputs::push`). A channel rests in `GENERAL` from its first frame, so a frame hands its channels
        /// to their readers by one dependency over all of them and names none in an image barrier, the surfaces it
        /// holds its histories to among them (`GBuffer::begin`, `handOver`). And no zone resets its queries by a
        /// command: the timer's are reset from the host as the frame begins. For a frame nothing filters and for a
        /// filtered one, whose cascade composes it.
        TEST_F(RtxFrameCostTest, aWarmFrameStatesItsInputsTwiceAndBarriersNoChannel)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            VulkanRenderer& renderer = getUnvalidatedRenderer();
            RendererProbe probe(renderer);
            SceneDesc scene = makeWall(identities);
            renderer.resize(size, size);
            Testing::standerOf(renderer).setScene(renderer, Rtx::SceneSlot::world(), scene, {});

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSun.mIrradiance = osg::Vec3f(2.0f, 2.0f, 2.0f);
            std::uint32_t index = 0;
            const auto frame = [&](const FrameOptions& options) {
                camera.mFrame = index++;
                probe.traceFrame(camera, options);
                renderer.finishFrame();
            };

            const TraceLayouts layouts = probe.getTracePasses().mInputs.layouts();
            const std::array<VkPipelineLayout, 2> traced{ layouts.mStages.getHandle(), layouts.mLaunches.getHandle() };
            for (const bool denoise : { false, true })
            {
                SCOPED_TRACE(denoise ? "filtered" : "unfiltered");
                const FrameOptions options{ .mReconstruction = ReconstructionRequest{ .mDenoise = denoise } };

                // Warm: the first frame lays the channels out, and two turn each held pair once.
                for (std::int32_t i = 0; i < 3; ++i)
                    frame(options);

                const GBuffer& channels = probe.getChain().getChannels();
                std::vector<VkImage> watched;
                watched.reserve(sEveryChannel.size() + 2);
                for (const Channel channel : sEveryChannel)
                    watched.push_back(channels.get(channel).getHandle());
                for (const Channel held : { Channel::Surface, Channel::PaneSurface })
                    watched.push_back(channels.getHeld(held).getHandle());

                const CountingCommands counting(traced, watched);
                frame(options);
                EXPECT_EQ(sRecorded.mTracePushes, 2u) << "set 0 for the launches, and for the stages";
                EXPECT_EQ(sRecorded.mTraceBinds, 2u) << "the shared sets for the launches, and for the stages";
                EXPECT_EQ(sRecorded.mWatchedBarriers, 0u) << "a channel named in an image barrier";
                EXPECT_EQ(sRecorded.mQueryResets, 0u) << "a query pool reset by a command";
            }
        }

        /// A texture arriving costs the device objects it is and nothing besides. The arrival frame has the
        /// least room: a cell crossing writes a couple of hundred textures into the array on one frame, and a
        /// vector the write grows would be growth on top of the upload. What is left is what a texture is: two
        /// images and the staging buffer their bytes travel in, each a device allocation the host holds a handle
        /// for. Warmed with one texture first, so the array's scratch and descriptor pool have reached size.
        TEST_F(RtxFrameCostTest, aTextureArrivingCostsWhatATextureIs)
        {
            constexpr std::uint32_t extent = 4;
            constexpr std::uint32_t slots = 64;
            constexpr std::uint32_t measured = 32;

            // What one texture is allowed: two images (each a `unique_ptr` for a device object), the staging
            // buffer, and the names those carry, which a build that names objects makes strings for
            // (`Rtx::sDebugNames`), measured at five apiece; the sixth is the batch's and the graveyard's lists.
            // Nothing may grow per texture, and a seventh is a buffer somebody made per arrival.
            constexpr std::size_t budgetPerTexture = 6;

            Device& device = getDevice();
            CommandPool& pool = getPool();

            // Flat and uncompressed, so the description is exact arithmetic rather than a file.
            const std::vector<std::uint8_t> texels(std::size_t{ extent } * extent * 4, 0xFF);
            const std::array<MipLevel, 1> levels{ MipLevel{ 0, extent, extent } };

            const auto describe = [&](TextureIndex slot) {
                return TextureData{
                    .mSlot = slot,
                    .mFormat = TextureFormat::Rgba8Unorm,
                    .mWidth = extent,
                    .mHeight = extent,
                    .mBytes = std::as_bytes(std::span(texels)),
                    .mLevels = levels,
                    .mName = "arrival",
                };
            };

            const SetLayout layout = TextureArray::describeLayout(device);
            const TexturePasses passes(device);
            TextureArrival rooms(device);
            Batch setup(pool);
            Testing::ArenaDevice arena(device);
            Testing::SceneStander stander(arena);
            TextureArray array(device, setup, layout, passes, rooms, slots);
            setup.flush();

            const auto arrive = [&](Batch& batch, TextureIndex slot) {
                const TextureData described = describe(slot);
                array.execute(
                    TextureArray::Executing{
                        .mBatch = batch, .mPasses = passes, .mArrival = rooms, .mArena = device.getContent() },
                    stander.operationsFor(arena, SceneSlot::world(), std::span(&described, 1)));
                stander.handedOver(DeviceEpoch{ .mValue = device.getTimeline().getNext() });
            };

            {
                Batch warm(pool);
                arrive(warm, TextureIndex(0));
                warm.flush();
            }

            // **One batch for all of them, which is how a cell arrives**: the renderer records every
            // texture of a crossing into one and flushes once. A batch apiece would be measuring the
            // command pool rather than the array.
            Batch batch(pool);

            const std::size_t spent = Testing::allocationsIn([&] {
                for (std::uint32_t slot = 1; slot <= measured; ++slot)
                    arrive(batch, TextureIndex(slot));
            });

            batch.flush();

            EXPECT_LE(spent, budgetPerTexture * measured)
                << spent << " allocations across " << measured << " arrivals, " << static_cast<double>(spent) / measured
                << " apiece";

            EXPECT_EQ(array.getHeld().mCount, measured + 1);
        }
    }
}
