#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2f>
#include <osg/Vec3f>
#include <volk.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/readback.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/wave.h>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtx/world/wavecascade.hpp>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/shaders/shared/wavetransform.h>

namespace Rtx
{
    namespace
    {
        /// Small enough to compare every texel against a hand-written wave, and large enough that
        /// the transform runs its five stages in each of its three ways: one on the way in, two in a pass, two on
        /// the way out.
        constexpr std::uint32_t sCount = 32;
        constexpr std::size_t sCells = std::size_t{ sCount } * sCount;

        /// How far from the middle a wave stands: the outermost of the ones below, so the first and the last row the
        /// passes run hold one.
        constexpr std::uint32_t sReach = 5;
        constexpr std::uint32_t sRows = 2 * sReach + 1;

        /// How wide the tile is. Round, so a texel is a whole number of units and the expectations
        /// below are exact rather than nearly so.
        constexpr float sExtent = 256.0f;

        /// The amplitudes, how fast each turns, the three packed fields the rows leave, and the
        /// twiddles.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::WAVE_ROWS_BINDINGS> sRowsBindings{
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_ROWS_BIND_AMPLITUDES, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_ROWS_BIND_TURN_RATES, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_ROWS_BIND_FIELD, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_BIND_TWIDDLES, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
        };

        /// The fields in, the two textures out, and the twiddles.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::WAVE_COLUMNS_BINDINGS> sColumnsBindings{
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_COLUMNS_BIND_FIELD, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_COLUMNS_BIND_SURFACE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_COLUMNS_BIND_CURVATURE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            VkDescriptorSetLayoutBinding{ Shaders::WAVE_BIND_TWIDDLES, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
        };

        /// What one texel of the surface and the curvature came out as.
        struct Sampled
        {
            osg::Vec2f mSlope;
            float mSlopeSquared{};
            float mHeightSquared{};

            osg::Vec3f mCurve;
        };

        /// The two the chain runs through, built once for a whole test.
        struct Passes
        {
            PipelineLayout mRowsLayout;
            PipelineLayout mColumnsLayout;
            ComputePipeline<Shaders::WaveRowsConstants> mRows;
            ComputePipeline<Shaders::WaveColumnsConstants> mColumns;

            explicit Passes(const Device& device)
                : mRowsLayout(computeLayout<Shaders::WaveRowsConstants>(device, sRowsBindings))
                , mColumnsLayout(computeLayout<Shaders::WaveColumnsConstants>(device, sColumnsBindings))
                , mRows(device, { .mLayout = mRowsLayout, .mModule = "waverows.comp.spv", .mName = "test-waverows" })
                , mColumns(device,
                      { .mLayout = mColumnsLayout, .mModule = "wavecolumns.comp.spv", .mName = "test-wavecolumns" })
            {
            }
        };

        /// Runs the whole chain — formed and transformed along the rows, transformed along the
        /// columns and unpacked — over one spectrum.
        std::vector<Sampled> run(const Device& device, CommandPool& pool, const Passes& passes,
            std::span<const osg::Vec2f> amplitudes, std::span<const float> turnRates, const osg::Vec2f& time)
        {
            const ComputePipeline<Shaders::WaveRowsConstants>& rows = passes.mRows;
            const ComputePipeline<Shaders::WaveColumnsConstants>& columns = passes.mColumns;

            const Buffer table = Buffer::staging(
                device.getMakers(), amplitudes.size_bytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "test");
            const Buffer turning = Buffer::staging(
                device.getMakers(), turnRates.size_bytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "test");
            const Buffer field = Buffer::deviceLocal(device.getMakers(),
                std::size_t{ 3 } * sRows * sCount * sizeof(osg::Vec2f), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "test");

            const std::array<osg::Vec2f, Shaders::WAVE_TWIDDLES> twiddles = waveTwiddles();
            const Buffer twiddling
                = Buffer::staging(device.getMakers(), sizeof(twiddles), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "test");

            table.write(amplitudes);
            turning.write(turnRates);
            twiddling.write(std::span<const osg::Vec2f>(twiddles));

            constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            const Image surface(MemoryUse::Essential, device.getMakers(),
                ImageDescription{
                    .mWidth = sCount, .mHeight = sCount, .mFormat = toVulkanFormat(WAVE_TILE_FORMAT), .mUsage = usage },
                "test-wave-surface");
            const Image curvature(MemoryUse::Essential, device.getMakers(),
                ImageDescription{
                    .mWidth = sCount, .mHeight = sCount, .mFormat = toVulkanFormat(WAVE_TILE_FORMAT), .mUsage = usage },
                "test-wave-curvature");

            const VkDescriptorBufferInfo whole[]{ { table.getHandle(), 0, VK_WHOLE_SIZE },
                { turning.getHandle(), 0, VK_WHOLE_SIZE }, { field.getHandle(), 0, VK_WHOLE_SIZE },
                { twiddling.getHandle(), 0, VK_WHOLE_SIZE } };

            const VkDescriptorImageInfo images[]{ { VK_NULL_HANDLE, surface.getView(), VK_IMAGE_LAYOUT_GENERAL },
                { VK_NULL_HANDLE, curvature.getView(), VK_IMAGE_LAYOUT_GENERAL } };

            pool.submitAndWait([&](VkCommandBuffer commands) {
                for (const Image* image : { &surface, &curvature })
                    image->transition(commands, Use::sUndefined, Use::sComputeWrite);

                DescriptorWrites formed(rows);
                formed.buffer(Shaders::WAVE_ROWS_BIND_AMPLITUDES, whole[0]);
                formed.buffer(Shaders::WAVE_ROWS_BIND_TURN_RATES, whole[1]);
                formed.buffer(Shaders::WAVE_ROWS_BIND_FIELD, whole[2]);
                formed.buffer(Shaders::WAVE_BIND_TWIDDLES, whole[3]);
                const Shaders::WaveRowsConstants shaped{
                    .mCount = sCount, .mReach = sReach, .mExtent = sExtent, .mTime = time
                };

                // A row a workgroup, and then a column a workgroup, as `WavePass` records them.
                dispatch(commands, rows, formed, shaped, Groups{ .mX = sRows });
                Testing::orderStorageWrites(commands);

                DescriptorWrites unpacking(columns);
                unpacking.buffer(Shaders::WAVE_COLUMNS_BIND_FIELD, whole[2]);
                unpacking.image(Shaders::WAVE_COLUMNS_BIND_SURFACE, images[0]);
                unpacking.image(Shaders::WAVE_COLUMNS_BIND_CURVATURE, images[1]);
                unpacking.buffer(Shaders::WAVE_BIND_TWIDDLES, whole[3]);
                const Shaders::WaveColumnsConstants unpacked{ .mCount = sCount, .mReach = sReach };

                dispatch(commands, columns, unpacking, unpacked, Groups{ .mX = sCount });
            });

            const std::vector<float> heights = Testing::readHalves(device, surface);
            const std::vector<float> curves = Testing::readHalves(device, curvature);

            std::vector<Sampled> read(sCells);
            for (std::size_t at = 0; at < sCells; ++at)
                read[at] = Sampled{
                    .mSlope = osg::Vec2f(heights[at * 4], heights[at * 4 + 1]),
                    .mSlopeSquared = heights[at * 4 + 2],
                    .mHeightSquared = heights[at * 4 + 3],
                    .mCurve = osg::Vec3f(curves[at * 4], curves[at * 4 + 1], curves[at * 4 + 2]),
                };

            return read;
        }

        struct RtxWaveFieldTest : Testing::DeviceTest
        {
        };

        /// One amplitude becomes the cosine it stands for, and its own two derivatives beside it.
        ///
        /// **Everything between the host's spectrum and the shader's surface, in one reading.** A
        /// single entry with no partner is still a real field, because the pass adds the conjugate
        /// at `-k` itself — so a lone `A` at wavevector `k` is the wave
        ///
        ///     h(x) = 2 A cos(k . x + w t)
        ///
        /// and the slope and the curvature are that differentiated once and twice. Getting the
        /// mirror index, the sign of the turn, the `i k` factors, the packing of two fields into one
        /// transform, or the half-grid shift wrong all move this somewhere the comparison sees.
        TEST_F(RtxWaveFieldTest, oneAmplitudeBecomesTheWaveItStandsForAndItsDerivatives)
        {
            const Device& device = getDevice();
            CommandPool& pool = getPool();
            const Passes passes(device);

            constexpr float amplitude = 0.5f;
            constexpr std::int32_t middle = static_cast<std::int32_t>(sCount) / 2;

            for (const std::pair<std::int32_t, std::int32_t>& place :
                { std::pair{ 3, 0 }, std::pair{ 0, -2 }, std::pair{ 2, -5 } })
            {
                const auto [alongX, alongY] = place;

                std::vector<osg::Vec2f> table(sCells);
                std::vector<float> turning(sCells, 0.0f);

                const std::size_t at
                    = static_cast<std::size_t>(alongY + middle) * sCount + static_cast<std::size_t>(alongX + middle);
                table[at] = osg::Vec2f(amplitude, 0.0f);

                // Nought, so the wave stands still and the expectation carries no phase of its own.
                // What the frequency does is tested where it comes from.
                const std::vector<Sampled> field = run(device, pool, passes, table, turning, osg::Vec2f());
                ASSERT_EQ(field.size(), sCells);

                const float step = Shaders::TAU / sExtent;
                const osg::Vec2f wavevector(step * static_cast<float>(alongX), step * static_cast<float>(alongY));
                const float texel = sExtent / static_cast<float>(sCount);

                for (std::uint32_t y = 0; y < sCount; ++y)
                    for (std::uint32_t x = 0; x < sCount; ++x)
                    {
                        const float phase
                            = texel * (wavevector.x() * static_cast<float>(x) + wavevector.y() * static_cast<float>(y));

                        const float wave = 2.0f * amplitude * std::cos(phase);
                        const float derivative = -2.0f * amplitude * std::sin(phase);

                        const Sampled& got = field[std::size_t{ y } * sCount + x];
                        const std::string where = " at " + std::to_string(x) + ", " + std::to_string(y) + " of "
                            + std::to_string(alongX) + ", " + std::to_string(alongY);

                        ASSERT_NEAR(got.mSlope.x(), wavevector.x() * derivative, 5e-3f) << "slope x" << where;
                        ASSERT_NEAR(got.mSlope.y(), wavevector.y() * derivative, 5e-3f) << "slope y" << where;

                        ASSERT_NEAR(got.mCurve.x(), -wavevector.x() * wavevector.x() * wave, 5e-3f)
                            << "curvature xx" << where;
                        ASSERT_NEAR(got.mCurve.y(), -wavevector.y() * wavevector.y() * wave, 5e-3f)
                            << "curvature yy" << where;
                        ASSERT_NEAR(got.mCurve.z(), -wavevector.x() * wavevector.y() * wave, 5e-3f)
                            << "curvature xy" << where;

                        // The two moments a mip chain is asked for, which have to be the squares of
                        // what sits beside them rather than anything of their own. **And the second
                        // is the whole of what pins the elevation**, which the pass does not store
                        // on its own: nothing shades from it, and the slope and the curvature carry
                        // its sign between them.
                        ASSERT_NEAR(got.mHeightSquared, wave * wave, 5e-3f) << "height squared" << where;
                        ASSERT_NEAR(got.mSlopeSquared, got.mSlope * got.mSlope, 5e-3f) << "slope squared" << where;
                    }
            }
        }

        /// **A band full of waves is their sum**, at every texel: each entry within reach of the middle drawn, the
        /// corners and the edges of the square included, against `h(x) = sum 2 Re(A e^{i k . x})` summed on the host in
        /// double. One wave alone leaves every butterfly but its own adding noughts, and a pass that took two points
        /// for each other's shows here at once.
        TEST_F(RtxWaveFieldTest, aBandOfWavesIsTheirSum)
        {
            const Device& device = getDevice();
            CommandPool& pool = getPool();
            const Passes passes(device);

            constexpr auto middle = static_cast<std::int32_t>(sCount / 2);
            constexpr auto reach = static_cast<std::int32_t>(sReach);
            constexpr auto side = static_cast<std::int32_t>(sCount);
            const auto cellOf = [](std::int32_t alongX, std::int32_t alongY) {
                return static_cast<std::size_t>(alongY + middle) * sCount + static_cast<std::size_t>(alongX + middle);
            };

            // Of a size that keeps the sum of 121 of them within the halves the tile holds, by a stride of its own so
            // no two neighbours are alike.
            std::vector<osg::Vec2f> table(sCells);
            for (std::int32_t y = -reach; y <= reach; ++y)
                for (std::int32_t x = -reach; x <= reach; ++x)
                {
                    const std::size_t at = cellOf(x, y);
                    table[at] = osg::Vec2f(static_cast<float>(at * 37 % 101) / 1010.0f - 0.05f,
                        static_cast<float>(at * 53 % 97) / 970.0f - 0.05f);
                }

            const std::vector<Sampled> field
                = run(device, pool, passes, table, std::vector<float>(sCells, 0.0f), osg::Vec2f());
            ASSERT_EQ(field.size(), sCells);

            constexpr double turn = 2.0 * std::numbers::pi / double{ sCount };
            constexpr double step = 2.0 * std::numbers::pi / double{ sExtent };
            for (std::int32_t v = 0; v < side; ++v)
                for (std::int32_t u = 0; u < side; ++u)
                {
                    double height = 0.0;
                    double slopeX = 0.0;
                    double slopeY = 0.0;
                    double curveXY = 0.0;
                    for (std::int32_t y = -reach; y <= reach; ++y)
                        for (std::int32_t x = -reach; x <= reach; ++x)
                        {
                            const osg::Vec2f amplitude = table[cellOf(x, y)];
                            const double phase = turn * static_cast<double>(x * u + y * v);
                            const double real = 2.0
                                * (double{ amplitude.x() } * std::cos(phase)
                                    - double{ amplitude.y() } * std::sin(phase));
                            const double turned = -2.0
                                * (double{ amplitude.x() } * std::sin(phase)
                                    + double{ amplitude.y() } * std::cos(phase));
                            height += real;
                            slopeX += step * x * turned;
                            slopeY += step * y * turned;
                            curveXY -= step * x * step * y * real;
                        }

                    // Within a half's step at one, 2^-10, for the slopes and the curvature, and twice the height by it
                    // for the square.
                    constexpr double close = 1.0 / 1024.0;
                    const Sampled& got = field[static_cast<std::size_t>(v) * sCount + static_cast<std::size_t>(u)];
                    const std::string where = " at " + std::to_string(u) + ", " + std::to_string(v);
                    ASSERT_NEAR(got.mSlope.x(), slopeX, close) << "slope x" << where;
                    ASSERT_NEAR(got.mSlope.y(), slopeY, close) << "slope y" << where;
                    ASSERT_NEAR(got.mCurve.z(), curveXY, close) << "curvature xy" << where;
                    ASSERT_NEAR(got.mHeightSquared, height * height, close * std::max(1.0, 2.0 * height * height))
                        << "height squared" << where;
                }
        }

        /// A wave a hundred hours into its clock stands where its phase says, to the float's last
        /// place, and so does a wave at a phase in each quarter of a turn.
        ///
        /// **What the clock in two halves is for.** The phase is `rate * seconds` in turns, and at
        /// 360,000 s one float holding the clock steps by 1/32 of a second and one holding the
        /// product 2.9 × 360,000 = 1,044,000 turns steps by 1/8 of a turn: taken that way the phase
        /// comes to 0.375 of a turn where it is 0.391, and the height's square below is a tenth
        /// out. The expected phase is the fraction of the same product in long double.
        ///
        /// **And the quarters are what `phasorAt` turns exactly.** At 2.9 turns a second the short
        /// clocks stand at 0.087, 0.29, 0.87 and 0.957 of a turn: the nearest quarters are nought,
        /// one, three and four, and the hundred hours two — a rotation by each power of `i`, and
        /// four quarters, which is nought again.
        TEST_F(RtxWaveFieldTest, aWaveAHundredHoursInStandsWhereItsPhaseSays)
        {
            const Device& device = getDevice();
            CommandPool& pool = getPool();
            const Passes passes(device);

            constexpr float amplitude = 0.5f;
            constexpr float rate = 2.9f;
            constexpr std::int32_t middle = static_cast<std::int32_t>(sCount) / 2;
            constexpr std::int32_t alongX = 3;

            std::vector<osg::Vec2f> table(sCells);
            std::vector<float> turning(sCells, 0.0f);
            const std::size_t at
                = static_cast<std::size_t>(middle) * sCount + static_cast<std::size_t>(alongX + middle);
            table[at] = osg::Vec2f(amplitude, 0.0f);

            // At the partner as well, which the pass turns by its own rate: a sea's dispersion is
            // the same at `-k` as at `k`.
            const std::size_t mirror
                = static_cast<std::size_t>(middle) * sCount + static_cast<std::size_t>(middle - alongX);
            turning[at] = rate;
            turning[mirror] = rate;

            for (const double seconds : { 360000.123, 0.03, 0.1, 0.3, 0.33 })
            {
                const osg::Vec2f clock = splitSeconds(seconds);
                const std::vector<Sampled> field = run(device, pool, passes, table, turning, clock);
                ASSERT_EQ(field.size(), sCells);

                const long double turns = static_cast<long double>(rate)
                    * (static_cast<long double>(clock.x()) + static_cast<long double>(clock.y()));
                const auto phase
                    = static_cast<float>((turns - std::floor(turns)) * 2.0L * std::numbers::pi_v<long double>);

                const float wavenumber = Shaders::TAU / sExtent * static_cast<float>(alongX);
                const float texel = sExtent / static_cast<float>(sCount);
                for (std::uint32_t x = 0; x < sCount; ++x)
                {
                    const float wave = 2.0f * amplitude * std::cos(texel * wavenumber * static_cast<float>(x) + phase);
                    const float derivative
                        = -2.0f * amplitude * std::sin(texel * wavenumber * static_cast<float>(x) + phase);

                    const Sampled& got = field[x];
                    ASSERT_NEAR(got.mHeightSquared, wave * wave, 5e-3f)
                        << "height squared at " << x << ", " << seconds << " s";
                    ASSERT_NEAR(got.mSlope.x(), wavenumber * derivative, 5e-3f)
                        << "slope at " << x << ", " << seconds << " s";
                }
            }
        }
    }
}
