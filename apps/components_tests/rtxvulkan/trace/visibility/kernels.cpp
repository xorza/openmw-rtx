#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/bound.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtxvulkan/device/bringup/instance.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinecache.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinereport.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/rtxvulkan/trace/fogvolume.hpp>
#include <components/rtxvulkan/trace/traceinputs.hpp>
#include <components/rtxvulkan/trace/tracekernels.hpp>
#include <components/rtxvulkan/trace/tracetuple.hpp>
#include <components/rtxvulkan/vulkanrenderer.hpp>

namespace Rtx
{
    namespace
    {
        /// **Every tuple compiled once for the binary**, and read by every test that reads the
        /// specialized table: two tests that each made it compiled every tuple twice, 57 s between them.
        ///
        /// **On a device of its own over the shipped shaders** (`getShippedShaders`), on the unvalidated
        /// harness's instance: what the driver compiled is measured of what the game runs, and the census's
        /// counting, which the harness's devices carry, is no part of a ceiling.
        struct SpecializedKernels
        {
            explicit SpecializedKernels(const Instance& instance)
                : mDevice(instance, PhysicalDevice::select(instance.getHandle(), {}), Testing::getShippedShaders(),
                      Testing::getPipelineCacheSpec(), DeviceReport{})
                , mTextures(TextureArray::describeLayout(mDevice))
                , mChannels(GBuffer::describeLayout(mDevice))
                , mVolume(FogVolume::describeLayout(mDevice))
                , mInputs(mDevice, mTextures, mChannels, mVolume)
                , mCompiled(mDevice, mInputs.layouts(), KernelOptions{})
            {
                mCompiled.list(mKernels);
            }

            SpecializedKernels(const SpecializedKernels&) = delete;
            SpecializedKernels& operator=(const SpecializedKernels&) = delete;
            ~SpecializedKernels() = default;

            Device mDevice;
            SetLayout mTextures;
            SetLayout mChannels;
            SetLayout mVolume;
            TraceInputs mInputs;
            TraceKernels mCompiled;
            std::vector<NamedKernel> mKernels;
        };

        /// Let go of after the suite's last test, while the device it stands on is whole.
        Testing::Once<SpecializedKernels> sSpecialized;

        const SpecializedKernels& specialized()
        {
            return sSpecialized.get(
                [] { return std::make_unique<SpecializedKernels>(*Testing::getUnvalidatedHarness().mInstance); });
        }

        /// The three layouts every kernel of the pass names, which the renderer would own.
        ///
        /// **On the unvalidated device**, for the reason `getUnvalidatedHarness` gives: the layers
        /// took a second over the seven kernels the suite's renderer made and they checked already.
        class RtxVisibilityKernelsTest : public Testing::DeviceTest
        {
        protected:
            RtxVisibilityKernelsTest()
                : Testing::DeviceTest(Testing::Validation::Unvalidated)
            {
            }

            static void TearDownTestSuite() { sSpecialized.release(); }

            SetLayout mTextures = TextureArray::describeLayout(getDevice());
            SetLayout mChannels = GBuffer::describeLayout(getDevice());
            SetLayout mVolume = FogVolume::describeLayout(getDevice());
        };

        /// The kernels are counted as they land, the count never goes back, and it reaches the whole only once
        /// the compile is over. What a frame draws with is the full tuple's eleven (a stage's each: the trace, the
        /// water's walk, the paint, its direct light, the lamp lists, media, layers, bounce, the bounce's landing and
        /// the ambient's stage; and the froxels' launch) beside the 5 kernels no tuple changes (the air's two and the
        /// sprites' three); every other tuple compiles behind them, a tuple a step, 5 of them: a sea or none, by
        /// the three classes, but the full tuple, one of those.
        ///
        /// Only the full tuple is watched as it compiles, the rest read off the suite's renderer, which made
        /// every tuple before any test ran (`Testing::getRenderer` waits for `KernelSet::Every`): every kernel
        /// made again under the layers would be seconds of this binary for an answer the 16 already give.
        TEST_F(RtxVisibilityKernelsTest, theKernelsAreCountedAsTheyLandAndTheCountEndsWithTheCompile)
        {
            const TraceInputs inputs(getDevice(), mTextures, mChannels, mVolume);
            const TraceKernels pass(getDevice(), inputs.layouts(), KernelOptions{ .mSpecialize = false });
            constexpr std::uint32_t drawing = 10 + 1 + 5;

            JobProgress progress = pass.await(KernelSet::Drawing, std::chrono::milliseconds::zero());
            const Testing::WaitBound bound(Testing::sColdPatience);
            while (!progress.isDone())
            {
                ASSERT_FALSE(bound.passed()) << progress.mMade << " of " << progress.mCount << " kernels made";
                ASSERT_EQ(progress.mCount, drawing);
                ASSERT_LT(progress.mMade, progress.mCount);

                const std::uint32_t before = progress.mMade;
                progress = pass.await(KernelSet::Drawing, std::chrono::milliseconds(1));
                ASSERT_GE(progress.mMade, before);
            }

            EXPECT_EQ(progress.mMade, drawing);
            EXPECT_EQ(progress.mCount, drawing);
            EXPECT_NO_THROW(pass.await(KernelSet::Every, std::chrono::hours(1)));

            // A pass that specializes nothing has nothing behind the full tuple to wait for.
            const JobProgress unspecialized = pass.await(KernelSet::Every, std::chrono::milliseconds::zero());
            EXPECT_EQ(unspecialized.mMade, drawing);
            EXPECT_EQ(unspecialized.mCount, drawing);

            ASSERT_TRUE(Testing::getRenderer().getProfile().mSpecializeKernels);
            const JobProgress first
                = Testing::getRenderer().awaitKernels(KernelSet::Drawing, std::chrono::milliseconds::zero());
            EXPECT_EQ(first.mMade, drawing);
            EXPECT_EQ(first.mCount, drawing);
            const JobProgress every
                = Testing::getRenderer().awaitKernels(KernelSet::Every, std::chrono::milliseconds::zero());
            EXPECT_EQ(every.mMade, drawing + 5u);
            EXPECT_EQ(every.mCount, drawing + 5u);
        }

        /// No kernel spills past its ceiling, where the driver says (`PipelineReport::compiledUseOf`), in any tuple
        /// a frame runs. A kernel that spills runs at the speed of its scratch: the inline trace's, 800 words a
        /// lane through 256 registers, drew an 80x45 frame of a low-end AMD integrated GPU in 650 ms
        /// (`docs/research/2026-10-21-amd-integrated-stage-times.md`).
        ///
        /// - Each target driver's own ceilings, each one that only falls: AMD's own driver, RADV and NVIDIA,
        ///   each read by its own names (`CompiledUse`), since one compiler's count is no count of another's.
        ///   A driver with none is a failure: the targets are those three.
        /// - **A row holds every tuple of its stage that agrees with the constants it names, and of the rows
        ///   that hold a tuple the one naming the most is its ceiling**, as Mesa's CI keeps a driver's list of
        ///   expected failures: a ceiling's reason is a stage's, and a tuple is its stage with code taken out.
        ///   Refused: a recorded figure a kernel and tuple, as Mesa's shader-db compares two listings, some 330
        ///   lines a driver with no reason beside any, each stale on the two drivers not at hand.
        /// - No scratch and 128 registers at most, but where a kernel holds more, at what it holds: the
        ///   trace's stages, whose walks keep their records live through one loop ("The spill gate holds what
        ///   each kernel spills"). 128 registers run eight waves on an RDNA SIMD and 256 four, and a ray tracer
        ///   lives on the waves that hide its memory. Counted for a 32-lane wave, which the trace's dispatch is
        ///   pinned to (`SubgroupSize::ThirtyTwo`) and every driver that reports an executable says it ran.
        /// - The shared memory each holds: what a kernel declares plus what the compiler keeps there (a ray
        ///   query's traversal, 2048 bytes on AMD's driver, on NVIDIA's what each kernel's live state asks), so
        ///   a rise is a cost the gate names, as a spill is.
        /// - A launch's stack at what each holds, every driver answering it: the most any driver reports, one
        ///   ceiling for every card. RADV's, measured on the integrated GPU, where NVIDIA's driver reported
        ///   none for three of the four launches and 48 bytes for the sprites' composite. AMD's driver reports
        ///   a launch's registers as a stub of three; its spills show in the stack. The sprites' composite is the
        ///   handheld's, under Mesa 26.2.0-devel: 608 bytes of its two ray queries and 17 registers spilled past
        ///   the 128 a launch has, 676 rounded up to a multiple of 32. The drm-shim's Mesa 26.2.3 holds it at 672.
        TEST_F(RtxVisibilityKernelsTest, noKernelSpillsPastItsCeiling)
        {
            /// The tuples a row holds: those that agree with each constant it names, every tuple where it names
            /// none.
            struct TupleSet
            {
                std::optional<bool> mSea = std::nullopt;
                std::optional<bool> mMaps = std::nullopt;
                std::optional<bool> mRelief = std::nullopt;

                bool holds(const TraceTuple& tuple) const
                {
                    const auto agrees = [](const std::optional<bool> named, const bool has) {
                        return !named.has_value() || *named == has;
                    };
                    return agrees(mSea, tuple.mSea) && agrees(mMaps, tuple.hasMaps())
                        && agrees(mRelief, tuple.hasRelief());
                }

                std::ptrdiff_t named() const
                {
                    const std::array constants{ mSea, mMaps, mRelief };
                    return std::ranges::count_if(
                        constants, [](const std::optional<bool> constant) { return constant.has_value(); });
                }
            };
            struct Ceiling
            {
                std::uint64_t mScratch;
                std::uint64_t mRegisters;
                std::uint64_t mShared;
            };
            struct Row
            {
                std::string_view mName;
                TupleSet mTuples;
                Ceiling mCeiling;
            };
            struct DriverCeilings
            {
                VkDriverId mDriver;

                /// What holds a kernel no row does.
                Ceiling mRule;
                std::span<const Row> mRows;
            };

            // Measured on a low-end AMD integrated GPU under AMD's Windows driver 26.8.1, in every tuple, none of
            // which holds scratch, and held by the tuples without a dark map's alpha since its read left every
            // kernel: every other tuple is the whole one with code taken out and stands at or under its figure
            // (`docs/research/2026-11-13-amd-integrated-register-tiers.md`). `visibility` under the rule since a
            // hit's vertex colours and a relief's layers' frame stand past the ground stack; the water and media
            // at what they hold since each walk resolves its hit once ("A walk resolves the surface it ends on
            // once"); the landing under the rule since it reads no normal map and makes its lobe diffuse, 112 at
            // most (`docs/research/2026-11-19-one-kernel-registers.md`); `panes` with no
            // scratch since a layer under the water takes its column's shafts from `media`
            // (`docs/research/2026-11-12-panes-column-ratio.md`), and at 256 with a sea, four waves as at 248,
            // since a path end's rays are asked at their turns
            // (`docs/research/2026-11-15-radv-wave-tiers.md`). With one stack of layers and a solid's glow stored
            // ahead of its gather, `direct` stands under the rule in every tuple, the water's stage at 161 and
            // `panes` at 192 where the frame has neither a sea nor a mod's maps
            // (`docs/research/2026-11-30-stage-records-and-stores.md`). With a hit's colours interpolated ahead of the
            // rows read past the ground stack, `panes` at 192 in every tuple with no sea, where the maps' held 234
            // (`docs/research/2026-12-03-resolve-order-registers.md`). A step that compiler fits the kernel to and
            // a line from 234: a hit's inverse is made where its place reads it, which holds it there with an
            // instance's anchor in its transforms (`docs/research/2026-12-06-panes-registers-at-a-step.md`).
            constexpr std::array<Row, 4> sAmd{ {
                { "water", {}, { 0, 161, 2048 } },
                { "media", {}, { 0, 192, 2048 } },
                { "panes", {}, { 0, 256, 2048 } },
                { "panes", { .mSea = false }, { 0, 192, 2048 } },
            } };
            // Measured on a high-end NVIDIA laptop GPU under driver 620.70.06, in every tuple. Its compiler keeps
            // what a stage's registers do not hold in shared memory, up to a figure its register count sets —
            // 4224 bytes a workgroup at 80 registers, 4992 at 96, 6272 at 128 — and what is over in a lane's
            // local memory, its scratch: one spill in two places, which it takes over more registers
            // (`docs/research/2026-11-14-nvidia-register-spills.md`). So a row holds a stage's scratch at what it
            // is and not at none, and its registers at the count the compiler steps to, 80, 96 or 128. The maps
            // decide that count in most stages, and a tuple without them holds fewer registers and more shared
            // memory: here a tuple with code taken out is not held by the tuple it was taken from. Measured
            // again once the stages carried less through their rays and their resolve
            // (`docs/research/2026-11-15-radv-wave-tiers.md`): no stage stands at 168 registers, the eye's at 96
            // in every tuple, and `panes` holds its 6272 bytes and up to 96 of a lane's local memory in all. With
            // a mod's maps read in every tuple with the maps (`docs/research/2026-11-19-one-kernel-registers.md`) the
            // landing, which reads no normal map and makes its lobe diffuse, holds in every tuple what it held without
            // the maps; and the eye's stage and the water's, which store the solid they end on and resolve none of
            // it, 94 and 128 registers in every tuple, the trace's own 80 where it has no sea with 1152 bytes of
            // shared memory. Measured again under 620.73.04, where `direct` keeps 3456 bytes in shared memory with the
            // maps and 2688 without, `panes` up to 80 of a lane's local memory, and the bounce with the maps 112
            // registers and 96 with a relief. The landing with 896 bytes of shared memory since a see-through surface's
            // glow is weighted as a blend in display values draws it: a spill held in shared memory, which no bench
            // showed
            // (`docs/research/2026-11-14-nvidia-register-spills.md`). With the maps at 1152 since a map reads the set
            // and the transform of its own unit, on the first set too where its unit is apart from the diffuse's
            // (`docs/research/2026-11-28-texture-coordinate-sets.md`).
            // The paint, which resolves the decal alone, at 80 registers, keeping 384 bytes of it in shared memory with
            // the maps.
            // The eye's peel keeping four layers ahead a traversal (`LAYERS_KEPT`), a queue its loop carries through
            // each layer: the eye's stage keeps 2688 bytes of shared memory, and `panes` steps to 168 registers, which
            // gave a crystal's cluster back 0.32 ms of the desk's frame and moved no room of one layer a pixel
            // (`docs/research/2026-11-30-panes-and-paint-bench.md`).
            // One stack of layers for both eyes (`PaneStack`), nineteen values fewer through each layer: `panes` steps
            // down to 128 registers in every tuple and keeps up to 112 bytes of a lane's local memory with a sea, 0.004
            // to 0.009 ms of the desk's `panes` for 2.2 ms of the handheld's at a crystal's cluster
            // (`docs/research/2026-11-30-stage-records-and-stores.md`).
            // `fog integrate` holds its column depths, floats a thread read at an index the tent's loop leaves
            // unrolled, which the compiler keeps in shared memory and not a lane's local memory. `lamp lists`
            // holds its tile's tables, three words a lamp a tile's rays can reach and the list,
            // `3 × 128 × 4 + 8 × 4` and the count.
            // `fog scatter` as a dispatch, which reports what a launch does not.
            // A candidate read without asking its type: `panes` steps to 168 registers with a sea and no maps, and with
            // a relief and no sea, and runs 13 to 17% shorter with the one and level with the other
            // (`docs/research/2026-12-29-gpu-pipeline.md`).
            constexpr std::array<Row, 17> sNvidia{ {
                { "visibility", {}, { 0, 96, 2688 } },
                { "water", {}, { 0, 128, 640 } },
                { "direct", {}, { 0, 128, 3456 } },
                { "direct", { .mMaps = false }, { 0, 96, 2688 } },
                { "media", {}, { 0, 128, 5504 } },
                { "panes", {}, { 112, 128, 6272 } },
                { "panes", { .mSea = true, .mMaps = false }, { 112, 168, 6272 } },
                { "panes", { .mSea = false, .mMaps = true, .mRelief = true }, { 112, 168, 6272 } },
                { "landing", {}, { 0, 96, 896 } },
                { "landing", { .mMaps = true }, { 0, 96, 1152 } },
                { "bounce", { .mMaps = false }, { 0, 80, 0 } },
                { "bounce", { .mMaps = true }, { 0, 96, 896 } },
                { "bounce", { .mMaps = true, .mRelief = false }, { 0, 112, 0 } },
                { "fog scatter", {}, { 64, 128, 1152 } },
                { "fog integrate", {}, { 0, 128, 1792 } },
                { "lamp lists", {}, { 0, 128, 1584 } },
                { "paint", {}, { 0, 80, 384 } },
            } };
            // Measured on the handheld's integrated GPU under RADV, Mesa 26.2.0, and compiled again by Mesa 26.2.7
            // for the same card under its drm-shim, in every tuple: a row holds the more of the two. A stage's
            // registers stand a step of sixteen under where they stood, and its waves one over, since its rays
            // are asked at their turns, a hit's rows are read again past the ground stack, the bounce's
            // hand-over is stored ahead of its ray and the eye's peel resolves once
            // (`docs/research/2026-11-15-radv-wave-tiers.md`). `media` and `panes` at what they held. A mod's maps
            // are read in every tuple since `docs/research/2026-11-19-one-kernel-registers.md`: the handheld's Mesa
            // holds the water's stage with a relief at 160, a step over the shim's. The landing at what it held without
            // the maps in every tuple, since it reads no normal map and makes its lobe diffuse. The eye's stage at 96
            // and the water's at 144 in every tuple, since they store the solid they end on and resolve none of it,
            // which `direct` resolves and shades: 128 with the maps, and 144 with a relief, whose march's depth stands
            // live through the rest of the resolve to be stored. The landing with the maps at 112, a step over, since a
            // map reads the set its unit names past the second, whose place in the address is the one value more it
            // holds (`docs/research/2026-11-28-texture-coordinate-sets.md`). The eye's peel keeping four layers ahead a
            // traversal (`LAYERS_KEPT`), a queue its loop carries through each layer, holds the eye's stage at 112, 128
            // with a relief, and `panes` at 256 in every tuple: a crystal's cluster gave back 7.1 ms of the handheld's
            // frame, and a room of one layer a pixel 0.24 ms of its trace
            // (`docs/research/2026-11-30-panes-and-paint-bench.md`). One stack of layers for both eyes holds `panes`
            // at 192 without the maps, five waves, and `direct`, which takes the solid's glow ahead of its gather, at
            // the rule's 128 with a relief (`docs/research/2026-11-30-stage-records-and-stores.md`). The eye's stage at
            // 112 with a relief too, since a layer's eye in its relief's frame is made ahead of its sheet's point
            // (`docs/research/2026-12-03-resolve-order-registers.md`).
            constexpr std::array<Row, 12> sRadv{ {
                { "visibility", {}, { 0, 112, 2048 } },
                { "water", {}, { 0, 144, 2048 } },
                { "water", { .mRelief = true }, { 0, 160, 2048 } },
                { "direct", { .mMaps = false }, { 0, 96, 2048 } },
                { "media", {}, { 0, 176, 2048 } },
                { "panes", {}, { 0, 256, 2048 } },
                { "panes", { .mMaps = false }, { 0, 192, 2048 } },
                { "bounce", { .mMaps = true }, { 0, 112, 2048 } },
                { "bounce", { .mMaps = false }, { 0, 80, 2048 } },
                { "landing", {}, { 0, 96, 2048 } },
                { "landing", { .mMaps = true }, { 0, 112, 2048 } },
                { "unbounced", {}, { 0, 80, 2048 } },
            } };
            const std::array sDrivers{
                DriverCeilings{ VK_DRIVER_ID_AMD_PROPRIETARY, { 0, 128, 2048 }, sAmd },
                DriverCeilings{ VK_DRIVER_ID_MESA_RADV, { 0, 128, 2048 }, sRadv },
                DriverCeilings{ VK_DRIVER_ID_NVIDIA_PROPRIETARY, { 0, 128, 0 }, sNvidia },
            };
            constexpr std::array<std::pair<std::string_view, std::uint64_t>, 2> sStacks{ {
                { "sprite composite", 704 },
                { "sprite shelter", 320 },
            } };

            const VkDriverId driver = getDevice().getLogical().getPhysicalDevice().getProperties().mVulkan12.driverID;
            const auto measured = std::ranges::find(sDrivers, driver, &DriverCeilings::mDriver);
            ASSERT_NE(measured, sDrivers.end()) << "no ceilings measured for driver " << driver;

            const SpecializedKernels& table = specialized();
            const std::vector<NamedKernel>& kernels = table.mKernels;

            // Each tuple by its index, which a listed kernel carries.
            std::array<TraceTuple, TraceTuple::sCount> tuples{};
            for (std::uint32_t at = 0; at < TraceTuple::sCount; ++at)
                tuples[at] = TraceTuple::at(at);
            std::array<bool, TraceTuple::sCount> listed{};
            std::uint32_t held = 0;
            for (const NamedKernel& kernel : kernels)
            {
                if (!std::exchange(listed[kernel.mTuple], true))
                    ++held;
            }
            ASSERT_EQ(held, TraceTuple::sCount) << "the tuples held";
            ASSERT_EQ(std::ranges::count(kernels, TraceTuple{}.index(), &NamedKernel::mTuple), 10 + 1 + 5);

            // Named with its tuple's constants, but a kernel no tuple changes, which is listed once.
            std::vector<std::string> names;
            for (const NamedKernel& kernel : kernels)
            {
                const bool tupled = std::ranges::count(kernels, kernel.mName, &NamedKernel::mName) > 1;
                names.push_back(tupled ? tuples[kernel.mTuple].describe(kernel.mName) : std::string(kernel.mName));
            }

            // **Every driver's rows are read against the listing, whichever driver runs**, since which row is a
            // kernel's ceiling asks no device: a row that is no kernel's names a stage or a tuple nothing has,
            // and two that hold a kernel and name as many constants leave its ceiling to their order.
            std::vector<Ceiling> ceilings(kernels.size(), measured->mRule);
            for (const DriverCeilings& stated : sDrivers)
            {
                std::vector<bool> used(stated.mRows.size(), false);
                for (std::size_t at = 0; at < kernels.size(); ++at)
                {
                    std::optional<std::size_t> ceiling;
                    std::ptrdiff_t named = -1;
                    std::int32_t alike = 0;
                    for (std::size_t row = 0; row < stated.mRows.size(); ++row)
                    {
                        const Row& candidate = stated.mRows[row];
                        if (kernels[at].mName != candidate.mName
                            || !candidate.mTuples.holds(tuples[kernels[at].mTuple]))
                            continue;

                        const std::ptrdiff_t count = candidate.mTuples.named();
                        if (count == named)
                            ++alike;
                        if (count > named)
                        {
                            ceiling = row;
                            named = count;
                            alike = 1;
                        }
                    }
                    EXPECT_LE(alike, 1) << "driver " << stated.mDriver << "'s rows that hold `" << names[at]
                                        << "` and name as many constants";
                    if (!ceiling.has_value())
                        continue;

                    used[*ceiling] = true;
                    if (stated.mDriver == driver)
                        ceilings[at] = stated.mRows[*ceiling].mCeiling;
                }

                for (std::size_t row = 0; row < used.size(); ++row)
                {
                    EXPECT_TRUE(used[row]) << "driver " << stated.mDriver << "'s row " << row << ", of `"
                                           << stated.mRows[row].mName << "`, is no kernel's ceiling";
                }
            }

            // **No ceiling lets a lane hold scratch the device would warn of** at a start
            // (`StatisticNames::mScratchFreeBytes`): what the gate passes, a player's log is quiet about.
            const std::uint64_t scratchFree
                = getDevice().getLogical().getPhysicalDevice().getDriver().mStatistics.mScratchFreeBytes;
            EXPECT_LE(measured->mRule.mScratch, scratchFree) << "the rule's scratch";
            for (const Row& row : measured->mRows)
            {
                EXPECT_LE(row.mCeiling.mScratch, scratchFree) << "the scratch of a row of `" << row.mName << "`";
            }

            for (std::size_t at = 0; at < kernels.size(); ++at)
            {
                const NamedKernel& kernel = kernels[at];
                const Ceiling& ceiling = ceilings[at];
                const std::string& name = names[at];

                const CompiledUse use = table.mDevice.getPipelineReport().compiledUseOf(
                    kernel.mPipeline->getHandle(), kernel.mPipeline->getBindPoint());
                // A launch's stack is its scratch on RADV, a lane's stack a lane: held as its stack.
                if (use.mScratchBytes.has_value() && !use.mStackBytes.has_value())
                {
                    EXPECT_LE(*use.mScratchBytes, ceiling.mScratch) << "the scratch of `" << name << "`";
                }

                if (use.mStackBytes.has_value())
                {
                    std::uint64_t stack = 0;
                    for (const auto& [launch, most] : sStacks)
                    {
                        if (kernel.mName == launch)
                            stack = most;
                    }
                    EXPECT_LE(*use.mStackBytes, stack) << "the stack of `" << name << "`";
                }
                else if (use.mRegisters.has_value())
                {
                    EXPECT_LE(*use.mRegisters, ceiling.mRegisters) << "the registers of `" << name << "`";
                }

                if (use.mSharedBytes.has_value())
                {
                    EXPECT_LE(*use.mSharedBytes, ceiling.mShared) << "the shared memory of `" << name << "`";
                }

                const bool stage = kernel.mName == "visibility" || kernel.mName == "water" || kernel.mName == "paint"
                    || kernel.mName == "direct" || kernel.mName == "media" || kernel.mName == "panes"
                    || kernel.mName == "bounce" || kernel.mName == "landing" || kernel.mName == "unbounced";
                if (stage && use.mSubgroupSize.has_value())
                {
                    EXPECT_EQ(*use.mSubgroupSize, 32u) << "the lanes of `" << name << "`";
                }
            }
        }

        /// **Tuples a stage reads alike share its pipeline** (`TraceKernels`): the unbounced
        /// stage reads the sea, so a tuple without one runs a pipeline of its own; the eye's stage reads a relief,
        /// so a tuple without one does too, and the maps in every tuple, so a tuple without them runs the pipeline
        /// with them. Of the stage pipelines listed, 11 are shared: the media stage reads neither the maps nor a
        /// relief, so its three tuples, each with a sea, run one pipeline; the paint stage reads neither the sea nor a
        /// relief, resolving its decal with no normal map (`NORMAL_MAP_UNREAD`), so its four tuples with the maps run
        /// one and its two without another; the landing reads no normal map and so no
        /// relief (`NORMAL_MAP_UNREAD`), so its four tuples with the maps run two; the eye's stage's two tuples with
        /// neither, one with a sea and one without, run their tuples' with the maps; and the water's stage's tuple
        /// with neither runs the one with the maps.
        TEST_F(RtxVisibilityKernelsTest, tuplesAStageReadsAlikeShareItsPipeline)
        {
            const std::vector<NamedKernel>& kernels = specialized().mKernels;
            const auto of = [&](std::string_view name, TraceTuple tuple) {
                const auto found = std::ranges::find_if(kernels,
                    [&](const NamedKernel& kernel) { return kernel.mName == name && kernel.mTuple == tuple.index(); });
                return found != kernels.end() ? found->mPipeline : nullptr;
            };

            const TraceTuple full{};
            const Pipeline* const whole = of("unbounced", full);
            ASSERT_NE(whole, nullptr);
            EXPECT_NE(of("unbounced", TraceTuple{ .mSea = false }), whole);
            const TraceTuple flat{ .mClass = StageClass::Maps };
            EXPECT_NE(of("visibility", flat), of("visibility", full));
            EXPECT_EQ(of("visibility", TraceTuple{ .mClass = StageClass::Plain }), of("visibility", flat));
            EXPECT_NE(of("visibility", flat), nullptr);

            std::vector<const Pipeline*> distinct;
            distinct.reserve(kernels.size());
            for (const NamedKernel& kernel : kernels)
                distinct.push_back(kernel.mPipeline);
            std::ranges::sort(distinct);
            const auto [first, last] = std::ranges::unique(distinct);
            distinct.erase(first, last);
            EXPECT_EQ(of("paint", TraceTuple{ .mSea = false, .mClass = StageClass::Maps }), of("paint", full));
            EXPECT_NE(of("paint", TraceTuple{ .mClass = StageClass::Plain }), of("paint", full));
            EXPECT_EQ(kernels.size() - distinct.size(), 11u) << "the stage pipelines shared tuples save";
        }

        /// A kernel that cannot be made is thrown to every ask, the bounded one included, and not only the
        /// first: a caller that caught it once must not go on to record from a table with a hole in it. The
        /// constructor returns before any kernel is made, so it is the one call that does not throw. A device
        /// of its own, whose shader set holds nothing, because the modules are the device's to find.
        TEST_F(RtxVisibilityKernelsTest, aKernelThatCannotBeMadeIsThrownToEveryAsk)
        {
            const Instance& instance = *mHarness.mInstance;
            const Device empty(instance, PhysicalDevice::select(instance.getHandle(), {}), ShaderSet{},
                PipelineCacheSpec{}, DeviceReport{});
            const SetLayout textures = TextureArray::describeLayout(empty);
            const SetLayout channels = GBuffer::describeLayout(empty);
            const SetLayout volume = FogVolume::describeLayout(empty);
            const TraceInputs inputs(empty, textures, channels, volume);
            const TraceKernels pass(empty, inputs.layouts(), KernelOptions{});

            EXPECT_THROW(pass.await(KernelSet::Drawing, std::chrono::hours(1)), InputError);
            EXPECT_THROW(pass.await(KernelSet::Drawing, std::chrono::hours(1)), InputError);
            EXPECT_THROW(pass.await(KernelSet::Every, std::chrono::milliseconds::zero()), InputError);
        }
    }
}
