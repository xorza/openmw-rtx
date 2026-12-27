#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/esm3/loadcell.hpp>
#include <components/rtx/common/radicalinverse.hpp>
#include <components/rtx/common/tableshapes.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/tables/fognoisemaker.hpp>
#include <components/rtx/world/fogbuilder.hpp>
#include <components/rtx/world/fognoise.hpp>
#include <components/rtx/world/skylight.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::int32_t sSize = static_cast<std::int32_t>(Shaders::FOG_FIELD_SIZE);
        constexpr std::int32_t sLevels = static_cast<std::int32_t>(Shaders::FOG_FIELD_LEVELS);

        std::int32_t sizeAt(std::int32_t level)
        {
            return static_cast<std::int32_t>(fogFieldSideAt(static_cast<std::uint32_t>(level)));
        }

        /// One texel of one level, as the two numbers the sampler hands back.
        osg::Vec2f texelAt(const FogField noise, std::int32_t level, std::int32_t x, std::int32_t y, std::int32_t z)
        {
            const std::int32_t size = sizeAt(level);
            const auto wrap = [size](std::int32_t v) { return ((v % size) + size) % size; };

            const std::size_t at = fogFieldOffsetAt(static_cast<std::uint32_t>(level))
                + 2
                    * ((static_cast<std::size_t>(wrap(z)) * static_cast<std::size_t>(size)
                           + static_cast<std::size_t>(wrap(y)))
                            * static_cast<std::size_t>(size)
                        + static_cast<std::size_t>(wrap(x)));

            return osg::Vec2f(static_cast<float>(noise[at]) / 255.0f, static_cast<float>(noise[at + 1]) / 255.0f);
        }

        /// What `textureLod` gives at a wrapping coordinate: trilinear between the eight texels the
        /// point falls among, with the texel's own value sitting at its centre.
        osg::Vec2f sampleAt(const FogField noise, std::int32_t level, const osg::Vec3f& uvw)
        {
            const auto size = static_cast<float>(sizeAt(level));
            const osg::Vec3f grid(uvw.x() * size - 0.5f, uvw.y() * size - 0.5f, uvw.z() * size - 0.5f);

            const auto x0 = static_cast<std::int32_t>(std::floor(grid.x()));
            const auto y0 = static_cast<std::int32_t>(std::floor(grid.y()));
            const auto z0 = static_cast<std::int32_t>(std::floor(grid.z()));

            const osg::Vec3f f(grid.x() - static_cast<float>(x0), grid.y() - static_cast<float>(y0),
                grid.z() - static_cast<float>(z0));

            osg::Vec2f total(0.0f, 0.0f);
            for (std::int32_t corner = 0; corner < 8; ++corner)
            {
                const std::int32_t dx = corner & 1;
                const std::int32_t dy = (corner >> 1) & 1;
                const std::int32_t dz = (corner >> 2) & 1;

                const float weight = (dx != 0 ? f.x() : 1.0f - f.x()) * (dy != 0 ? f.y() : 1.0f - f.y())
                    * (dz != 0 ? f.z() : 1.0f - f.z());
                total += texelAt(noise, level, x0 + dx, y0 + dy, z0 + dz) * weight;
            }

            return total;
        }

        /// The three scales `fogShape` reads, combined the way it combines them, at a world position.
        ///
        /// **The shader's own arithmetic and not a description of it**, because what this measures is
        /// a property of the number the shader produces.
        ///
        /// @param level which level of the chain to read every scale at. The shader picks it from the
        ///        march's own stride; a test says it outright, so it can ask about a level the shader
        ///        would never choose.
        float shapeAt(const FogField noise, const osg::Vec3f& position, std::int32_t level = 0)
        {
            const auto read = [&](const osg::Vec3f& at, float tile) {
                return sampleAt(noise, level, osg::Vec3f(at.x() / tile, at.y() / tile, at.z() / tile));
            };

            const osg::Vec2f coarse = read(position, Shaders::FOG_TILE);

            const float drag = Shaders::FOG_WARP / Shaders::FOG_FIELD_SPREAD;
            const osg::Vec3f warped(
                position.x() + (coarse.x() - 0.5f) * drag, position.y() + (coarse.y() - 0.5f) * drag, position.z());

            float total = coarse.x() - 0.5f;
            float squares = 1.0f;
            float amplitude = 1.0f;
            float tile = Shaders::FOG_TILE;

            // The shader's `FOG_TURN`: the identity, then the 3-4-5 and the 5-12-13 triangles.
            constexpr std::array<std::array<float, 2>, 3> turns{ { { 1.0f, 0.0f }, { 0.8f, 0.6f },
                { 0.3846154f, 0.9230769f } } };

            for (std::uint32_t scale = 1; scale < Shaders::FOG_SCALES; ++scale)
            {
                amplitude *= 0.5f;
                tile /= Shaders::FOG_LACUNARITY;

                const auto [c, sn] = turns[scale];
                const osg::Vec3f turned(c * warped.x() - sn * warped.y(), sn * warped.x() + c * warped.y(), warped.z());

                total += amplitude * (read(turned, tile).x() - 0.5f);
                squares += amplitude * amplitude;
            }

            return 0.5f + total / std::sqrt(squares);
        }

        /// Where to take the `index`-th sample of the field, over a box many tiles across.
        ///
        /// **Low-discrepancy and not a lattice.** The field repeats every `FOG_TILE` units, so a
        /// regular step lands on the same handful of places inside the tile however many samples are
        /// taken — measured, that put the field's own mean 0.09 of a spread off centre and carried
        /// the coverage with it. A Halton sequence covers the tile evenly, and converges faster than
        /// a random draw besides.
        ///
        /// A box and not a plane, because the field has a third axis and a plane through one
        /// would sample a single slice of it.
        osg::Vec3f haltonAt(std::uint32_t index)
        {
            const float span = 40.0f * Shaders::FOG_TILE;

            return osg::Vec3f(
                radicalInverse(index, 2) * span, radicalInverse(index, 3) * span, radicalInverse(index, 5) * span);
        }

        float smoothstep(float from, float to, float value)
        {
            const float t = std::clamp((value - from) / (to - from), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        /// How many points the two tests below measure over.
        ///
        /// The band's own variance is about an eighth, so a random draw of this many would carry a
        /// standard error of 0.0004 — and a Halton sequence carries less.
        constexpr std::uint32_t sHaltonCount = 1000000;

        /// What the field comes to at each of those points, taken once for the whole file.
        ///
        /// **The same million for two tests**: one about the band cut over the field, one about the
        /// field's own spread. The field and the sequence are both fixed, so a second walk is a fifth
        /// of a second spent on an answer already known.
        const std::vector<float>& shapes()
        {
            static const std::vector<float> taken = [] {
                std::vector<float> values(sHaltonCount);
                for (std::uint32_t index = 1; index <= sHaltonCount; ++index)
                    values[index - 1] = shapeAt(sFogNoise, haltonAt(index));

                return values;
            }();

            return taken;
        }

        /// Every level a march may read presents the same field to a sampler, and that is what one
        /// coverage band needs.
        ///
        /// **A level is the mean of the eight texels over it, so its own spread narrows going up.**
        /// A band cut against the full level's spread would clear almost nothing at the top of the
        /// chain, and the fog would then thin with distance for a reason nothing in the weather said.
        /// Every level is stretched back about its mean instead, so what a coarse step loses is the
        /// detail and never the amount of air — which is the argument `resolved` makes for a wave
        /// against a ray cone, made once here rather than at every step of every march.
        ///
        /// **Through the sampler and not off the texels**, because the two are not one field: a
        /// trilinear tap hands back values that cluster nearer the mean than the texels it blends,
        /// and the bake stretches for what the tap reads. So this reads the way `textureLod` does,
        /// at points no tap of the bake's own estimate landed on.
        TEST(RtxFogNoiseTest, everyLevelAMarchMayReadCarriesOneMeanAndOneSpread)
        {
            const FogField noise = sFogNoise;

            constexpr std::uint32_t count = 200000;
            const auto cap = static_cast<std::int32_t>(Shaders::FOG_FIELD_COARSEST);

            for (std::int32_t level = 0; level <= cap; ++level)
            {
                double total = 0.0;
                double squares = 0.0;
                for (std::uint32_t index = 1; index <= count; ++index)
                {
                    const osg::Vec3f uvw(radicalInverse(index, 2), radicalInverse(index, 3), radicalInverse(index, 5));
                    const osg::Vec2f pair = sampleAt(noise, level, uvw);
                    for (const float value : { pair.x(), pair.y() })
                    {
                        total += double{ value };
                        squares += double{ value } * double{ value };
                    }
                }

                const double mean = total / (2.0 * count);
                const double spread = std::sqrt(squares / (2.0 * count) - mean * mean);

                // Eight bits over a spread of 0.12 is a quantiser step of about a fiftieth of one,
                // and the clipped tail below moves both by less again.
                EXPECT_NEAR(mean, 0.5, 0.002) << "level " << level;
                EXPECT_NEAR(spread, double{ Shaders::FOG_FIELD_SPREAD }, 0.004) << "level " << level;
            }
        }

        /// **The field the build compiled in is the one the maker makes**, byte for byte: a table
        /// the build kept from an older maker would trace another fog than the tests here hold to.
        TEST(RtxFogNoiseTest, theCompiledFieldIsTheOneTheMakerMakes)
        {
            const std::vector<std::uint8_t> made = makeFogNoise();
            ASSERT_EQ(made.size(), sFogFieldBytes);

            const auto differs = std::ranges::mismatch(sFogNoise, made).in1;
            EXPECT_EQ(differs, sFogNoise.end()) << "the first byte apart is " << (differs - sFogNoise.begin());
        }

        /// The tail the eight bits cannot hold is small enough to cost nothing.
        ///
        /// **A field normalised to a standard deviation runs past the range that stores it.** Half a
        /// unit either way is four spreads, and what falls outside is clamped — which moves the mean
        /// and the spread the test above asserts. This is what says by how much.
        TEST(RtxFogNoiseTest, theTailTheStorageCannotHoldIsNegligible)
        {
            const FogField noise = sFogNoise;

            std::size_t clipped = 0;
            const auto count = std::size_t{ 2 } * sSize * sSize * sSize;
            for (std::size_t at = 0; at < count; ++at)
                if (noise[at] == 0 || noise[at] == 255)
                    ++clipped;

            EXPECT_LT(static_cast<double>(clipped) / static_cast<double>(count), 0.001)
                << clipped << " of " << count << " texels clamped";
        }

        /// The tile wraps, which is what lets one of it stand for a landscape.
        ///
        /// **A lattice that ran on past the last texel would seam.** The gradients are taken modulo
        /// the octave's own period, so the field crossing the far face is the field crossing the near
        /// one — and a sampler set to repeat then finds no edge at all.
        ///
        /// Measured as a step: across the wrap the neighbouring texels differ by no more than the
        /// pairs that straddle a lattice vertex anywhere else in the tile. A seam would show as a
        /// step far outside that spread.
        ///
        /// **Against the pairs that straddle a vertex, and not against every pair.** The smoothstep
        /// between two lattice values is flat at both of them, so two texels either side of a vertex
        /// differ by less than two in the middle of a cell — and the wrap sits on a vertex. Compared
        /// with every pair, a correct wrap reads as too smooth rather than as a seam.
        TEST(RtxFogNoiseTest, theTileWrapsWithNoSeamAcrossAnyFace)
        {
            const FogField noise = sFogNoise;

            const std::int32_t texelsPerCell = sSize / static_cast<std::int32_t>(Shaders::FOG_FIELD_CELLS);

            double inside = 0.0;
            std::size_t insideCount = 0;
            for (std::int32_t z = 0; z < sSize; ++z)
                for (std::int32_t y = 0; y < sSize; ++y)
                    for (std::int32_t x = texelsPerCell - 1; x + 1 < sSize; x += texelsPerCell)
                    {
                        inside
                            += double{ std::abs(texelAt(noise, 0, x, y, z).x() - texelAt(noise, 0, x + 1, y, z).x()) };
                        ++insideCount;
                    }

            const double typical = inside / static_cast<double>(insideCount);

            // The three faces, each against the slice that meets it on the other side.
            for (std::int32_t axis = 0; axis < 3; ++axis)
            {
                double across = 0.0;
                for (std::int32_t a = 0; a < sSize; ++a)
                    for (std::int32_t b = 0; b < sSize; ++b)
                    {
                        const auto pick = [&](std::int32_t along) {
                            if (axis == 0)
                                return texelAt(noise, 0, along, a, b);
                            if (axis == 1)
                                return texelAt(noise, 0, a, along, b);
                            return texelAt(noise, 0, a, b, along);
                        };

                        across += double{ std::abs(pick(sSize - 1).x() - pick(0).x()) };
                    }

                across /= static_cast<double>(std::size_t{ sSize } * sSize);

                // Half again on either side, which a seam would miss by orders rather than by a
                // fraction: two unrelated fields meeting would step by about the spread itself.
                EXPECT_GT(across, 0.5 * typical) << "axis " << axis;
                EXPECT_LT(across, 1.5 * typical) << "axis " << axis;
            }
        }

        /// The coverage band leaves `FOG_COVERAGE` of the air standing, which is what it is divided
        /// by.
        ///
        /// **So the noise redistributes the air rather than removing it.** The extinction the host
        /// derived is what a ray should cross on average — Morrowind's own view distance turned into a
        /// coefficient — and a band that clears two thirds of the ground would silently make the world
        /// three times clearer than the game says. Dividing by the band's own mean is what holds the
        /// average where it was.
        ///
        /// **Measured here rather than off a render, which is what makes the constant a measurement.**
        /// The frame-based test asserts the same thing to five per cent over nine viewpoints; this is
        /// the same number to four figures, over a lattice wide enough that no two samples share a
        /// tile.
        TEST(RtxFogNoiseTest, theCoverageBandLeavesTheShareTheDensityIsDividedBy)
        {
            double total = 0.0;
            for (const float shape : shapes())
                total += double{ smoothstep(Shaders::FOG_CLEARING, Shaders::FOG_SOLID, shape) };

            const double coverage = total / static_cast<double>(sHaltonCount);

            EXPECT_NEAR(coverage, double{ Shaders::FOG_COVERAGE }, 0.002) << "the band's own mean";
        }

        /// Every level a march may read clears about the same share of the air, and the first one
        /// it may not read is why there is a cap.
        ///
        /// **A level's texels carry one spread by construction, and a tap between them does not.**
        /// Trilinear filtering hands back values that cluster near the mean, so the band clears less
        /// and less as the chain runs out — and at the single texel that is the whole field's mean it
        /// clears half. Fog that thinned with distance for that reason is what a lamp then lit as an
        /// even glowing screen, with every tree in front of it a silhouette.
        ///
        /// **So `FOG_FIELD_COARSEST` is a measurement rather than a taste**: the last level whose
        /// coverage is still within a twentieth of the constant the density is divided by.
        ///
        /// **100 000 samples carry the four figures 200 000 did.** Against a million, every level
        /// read at 100 000 is within 0.00045 of its coverage and at 200 000 within 0.00076, both
        /// under a twentieth of the tolerance. At 50 000 a level is 0.00166 out, nearly a tenth.
        TEST(RtxFogNoiseTest, everyLevelAMarchMayReadClearsTheShareTheDensityIsDividedBy)
        {
            const FogField noise = sFogNoise;

            constexpr std::uint32_t count = 100000;
            const auto cap = static_cast<std::int32_t>(Shaders::FOG_FIELD_COARSEST);

            const auto coverageAt = [&](std::int32_t level) {
                double total = 0.0;
                for (std::uint32_t index = 1; index <= count; ++index)
                    total += double{ smoothstep(
                        Shaders::FOG_CLEARING, Shaders::FOG_SOLID, shapeAt(noise, haltonAt(index), level)) };

                return total / count;
            };

            for (std::int32_t level = 0; level <= cap; ++level)
                EXPECT_NEAR(coverageAt(level), double{ Shaders::FOG_COVERAGE }, 0.05 * double{ Shaders::FOG_COVERAGE })
                    << "level " << level;

            // The single texel is the whole field's own mean, and the band maps a mean to about half
            // what it leaves of the field itself. That is the collapse the cap stays in front of.
            EXPECT_LT(coverageAt(sLevels - 1), 0.6 * double{ Shaders::FOG_COVERAGE })
                << "the level the cap keeps a march off";
        }

        /// The three scales present the spread one of them has, which is what the band is cut against.
        ///
        /// **A weighted sum of independent draws carries the variance of the weights' squares.**
        /// Dividing by the plain sum would leave the stack narrower than one scale by a fifth, and
        /// the band would then clear a different share of the ground than it was measured against —
        /// silently, and only where more than one scale contributes.
        TEST(RtxFogNoiseTest, theStackOfScalesHasTheSpreadOneScaleHas)
        {
            double total = 0.0;
            double squares = 0.0;
            for (const float shape : shapes())
            {
                total += double{ shape };
                squares += double{ shape } * double{ shape };
            }

            const auto count = static_cast<double>(sHaltonCount);
            const double mean = total / count;
            const double spread = std::sqrt(squares / count - mean * mean);

            EXPECT_NEAR(mean, 0.5, 0.002);
            EXPECT_NEAR(spread, double{ Shaders::FOG_FIELD_SPREAD }, 0.004);
        }
    }

    namespace
    {
        /// A recorded fog depth becomes the extinction that halves where the original ramp does.
        ///
        /// The original engine fogs *linearly* between `view * (1 - depth)` and `view`, so it is
        /// half gone at `view * (1 - depth / 2)`, while an exponential is half gone at
        /// `ln(2) / sigma`. Over the game's own view range, clear weather's 0.69 is
        ///
        ///   ln(2) / (7168 * 0.655) = 1.4763e-4 per unit.
        TEST(RtxFogTest, aRecordedDepthBecomesTheExtinctionThatHalvesWhereTheOriginalRampDoes)
        {
            // **Passed rather than assumed**, because outdoors this renderer does not measure the
            // air against it: the world is built to `distant land cells` and fog tuned to a shorter
            // reach swallows all of it. What is checked here is the conversion, against the range the
            // original engine used, which is still what a room is measured by.
            constexpr float view = 7168.0f;

            EXPECT_NEAR(fogExtinction(0.69f, view), 1.4763e-4f, 1e-8f) << "clear weather";

            // Thicker weather is thicker, by the ratio the ramp itself gives: foggy's depth of 1.0
            // puts the half-way point at half the view range against clear's 0.655 of it.
            EXPECT_NEAR(fogExtinction(1.0f, view) / fogExtinction(0.69f, view), 0.655f / 0.5f, 0.001f)
                << "foggy weather against clear";

            // And a depth of zero is no fog at all rather than a ramp starting at the view distance,
            // which is what the original engine reads it as too.
            EXPECT_EQ(fogExtinction(0.0f, view), 0.0f);

            // **Past 1.514 the mean visibility over the view, and never the densest air.** The ramp
            // beyond a depth of one starts behind the eye, and its mean visibility over the view is
            // `1 / (2 depth)`: for Blizzard's 2.8, 1 / 5.6, which `(1 - e^-x) / x` reaches at an
            // optical depth of 5.5788493, 7.783e-4 per unit over 7168 — a half-life of 891 units,
            // where the half point was behind the eye and the air the densest there is, a screen of
            // fog colour. Each depth's air gives back its own mean, 2 and 3 as well; 1.5 still reads
            // the half point, `ln 2 / (7168 * 0.25)`. Only an infinite depth, which a cell's `AMBI`
            // density may be, is the densest air, a half-life of one unit.
            EXPECT_NEAR(deepestHalfPointDepth(), 1.5142767f, 1e-6f);
            EXPECT_NEAR(fogExtinction(2.8f, view), 7.783e-4f, 1e-7f) << "a blizzard";
            for (const float depth : { 1.6f, 2.0f, 2.8f, 3.0f, 40.0f })
            {
                const double x = double{ fogExtinction(depth, view) } * double{ view };
                EXPECT_NEAR((1.0 - std::exp(-x)) / x, 0.5 / double{ depth }, 1e-6) << "depth " << depth;
            }
            EXPECT_NEAR(fogExtinction(1.5f, view), std::log(2.0f) / (7168.0f * 0.25f), 1e-9f);
            EXPECT_LT(fogExtinction(2.8f, view), fogExtinction(3.0f, view)) << "a deeper record is denser air";

            // Continuous across the join, where the two rules agree: a part in ten thousand of
            // the depth either side moves the air by about as much, and not by a step.
            const float join = deepestHalfPointDepth();
            const float below = fogExtinction(join * (1.0f - 1e-4f), view);
            const float above = fogExtinction(join * (1.0f + 1e-4f), view);
            EXPECT_NEAR(above / below, 1.0f, 1e-3f);

            EXPECT_EQ(fogExtinction(std::numeric_limits<float>::infinity(), view), std::log(2.0f));
            EXPECT_EQ(fogExtinction(std::numeric_limits<float>::quiet_NaN(), view), 0.0f) << "no depth is no fog";

            // **And the reach is what scales it**: the same weather over four cells is thinner in
            // exactly that proportion, so ground built that far out is still there to be seen.
            EXPECT_NEAR(fogExtinction(0.69f, 4.0f * 8192.0f) / fogExtinction(0.69f, view), view / 32768.0f, 1e-5f)
                << "the air did not stretch with the world";
        }

        /// A room's air is thinner than the conversion above makes it, and by one fixed number.
        ///
        /// **The ramp and the medium part company indoors** — `sInteriorFogReach` says at length
        /// why, and the short of it is that the ramp is clear across the whole of a room where a
        /// medium cannot be, and that a lit medium is not a colour a pixel is mixed toward. What is
        /// checked here is that the stretch is applied and that it is the *only* thing separating a
        /// room's extinction from the raw conversion, since the game reaches the same number by a
        /// different route and the two may not drift.
        TEST(RtxFogTest, aRoomsAirIsStretchedPastTheRangeItsRecordWasWrittenAgainst)
        {
            // The shipped default of the range the original engine measures a room against, which is
            // what the stretch below was set against, and which this renderer does not read.
            constexpr float view = 7168.0f;

            // **The dial itself, pinned once**, so moving it is a deliberate line and never a
            // surprise. Everything below this is a property that holds at whatever it is set to.
            EXPECT_FLOAT_EQ(sInteriorFogReach, 25.0f * view);

            // A longer range is exactly that much less extinction: an exponential's half-life is
            // precisely the distance it is measured over. A ratio of a fortieth carries about four
            // billionths of float noise, so the bound is two orders above that and still far under
            // any drift a changed rule would cause.
            EXPECT_NEAR(
                fogExtinction(0.69f, sInteriorFogReach) / fogExtinction(0.69f, view), view / sInteriorFogReach, 1e-7f)
                << "a room is thinner than the ramp it came from, by the stretch and by nothing else";

            // The Seyda Neen customs office, whose depth of 0.75 is what the stretch was set
            // against:
            //
            //   sigma = ln(2) / (25 * 7168 * (1 - 0.375)) = 0.693147 / 112000 = 6.1888e-6 per unit
            //
            // against the 1.5472e-4 the unstretched conversion gives, which is what put a tenth of a
            // lamp-lit medium between the eye and a wall seven hundred units away.
            EXPECT_NEAR(fogExtinction(0.75f, sInteriorFogReach), 6.1888e-6f, 1e-10f);

            // **Proportional and not a floor**, so a denser room is still the denser one: foggy's
            // 1.0 against clear's 0.69 keeps exactly the ratio it had before the stretch.
            EXPECT_NEAR(fogExtinction(1.0f, sInteriorFogReach) / fogExtinction(0.69f, sInteriorFogReach),
                fogExtinction(1.0f, view) / fogExtinction(0.69f, view), 1e-5f);

            // And a room the record gives no fog at all still has none, however far it is measured
            // over — the stretch scales an extinction and never creates one.
            EXPECT_EQ(fogExtinction(0.0f, sInteriorFogReach), 0.0f);
        }

        /// A room's air does not move when the player changes how much world they want to see.
        ///
        /// **The whole reason for a constant.** The original engine measures a room's ramp against
        /// `viewing distance`, so raising the setting would thin the air in every windowless cellar
        /// in the game — a knob about how much world is built saying how a room feels. The value is
        /// that range's shipped default, written down rather than read.
        TEST(RtxFogTest, aRoomsAirIsWhatTheContentSaidAndNotWhatTheViewDistanceIs)
        {
            const ESM::Cell::AMBIstruct room{ .mFog = 0x00808080, .mFogDensity = 0.75f };
            EXPECT_NEAR(makeRoomLight(room).mFog.mExtinction, 6.1888e-6f, 1e-10f)
                << "the customs office, from its own record alone";
        }

        /// The air is as bright as the sky and in the weather's colour, and no channel of it is
        /// brighter than the light that lit it.
        ///
        /// **The sky's luminance and not its colour**, because the record is the horizon and holds
        /// the sky's colour already. A sky of (2, 3, 4) has a luminance of
        /// `0.2126 * 2 + 0.7152 * 3 + 0.0722 * 4 = 2.8586`, which is the air's brightest channel.
        ///
        /// **Normalised by the brightest channel and not by the luminance.** Blight's `Fog Day Color`
        /// is (128, 19, 19): its luminance is a twentieth of its red, so dividing by that would make
        /// the red four times the light that lit it. Against the maximum the red is exactly the sky's
        /// luminance and the other two are a seventh of it, which is a deep red darker than a clear
        /// day.
        TEST(RtxFogTest, theAirIsAsBrightAsTheSkyInTheWeathersColour)
        {
            const osg::Vec3f sky(2.0f, 3.0f, 4.0f);
            constexpr float level = 0.2126f * 2.0f + 0.7152f * 3.0f + 0.0722f * 4.0f;

            // A grey record is a grey air at the sky's luminance: the sky's blue is not the air's.
            const osg::Vec3f grey = fogColour(sky, osg::Vec3f(0.5f, 0.5f, 0.5f));
            EXPECT_FLOAT_EQ(grey.x(), level);
            EXPECT_FLOAT_EQ(grey.y(), level);
            EXPECT_FLOAT_EQ(grey.z(), level);

            // Blight, as the file records it: 128, 19, 19 over 255.
            const osg::Vec3f blight = fogColour(sky, osg::Vec3f(128.0f, 19.0f, 19.0f) / 255.0f);
            EXPECT_FLOAT_EQ(blight.x(), level) << "the brightest channel is the sky's luminance";
            EXPECT_FLOAT_EQ(blight.y(), level * 19.0f / 128.0f);
            EXPECT_FLOAT_EQ(blight.z(), level * 19.0f / 128.0f);

            // **The record's own colour, and not the record's times the sky's.** Clear noon's record
            // (0.617, 0.768, 1) under a dome whose mean is (0.283, 0.417, 0.731) keeps its own blue
            // to red, 1.62, where the product of the two came to 4.18.
            const osg::Vec3f clearHue(0.617f, 0.768f, 1.0f);
            const osg::Vec3f clear = fogColour(osg::Vec3f(0.283f, 0.417f, 0.731f), clearHue);
            EXPECT_FLOAT_EQ(clear.z() / clear.x(), clearHue.z() / clearHue.x());

            // And a grey sky of the same luminance lights it exactly as the blue one does.
            const osg::Vec3f greySky(level, level, level);
            const osg::Vec3f underGrey = fogColour(greySky, clearHue);
            const osg::Vec3f underBlue = fogColour(sky, clearHue);
            EXPECT_FLOAT_EQ(underGrey.x(), underBlue.x()) << "the sky's colour reached the air";
            EXPECT_FLOAT_EQ(underGrey.y(), underBlue.y());
            EXPECT_FLOAT_EQ(underGrey.z(), underBlue.z());

            // A record of nothing at all lights nothing rather than dividing by it.
            EXPECT_EQ(fogColour(sky, osg::Vec3f()), osg::Vec3f());
        }

        /// A weather with more fog has fog that reaches higher, and the wind stands it higher still.
        ///
        /// **The record is read twice and the two readings must agree about direction.**
        /// `fogExtinction` takes it as the view-range ramp the original engine wrote, and `fogLift`
        /// takes it as what the field is called — a depth. Foggy records 1.0 by day and 1.9 by
        /// night against clear's 0.69, so its air fills a bay where clear's lies in the hollows.
        ///
        /// **And the wind cannot stand in for the depth.** Bethesda puts foggy's wind at nought, so
        /// a layer driven by wind alone made the weather named foggy the shallowest of the ten.
        TEST(RtxFogTest, aWeatherWithMoreFogStandsItsLayerHigher)
        {
            // Clear by day, dead still: the layer the shader's own constant names.
            EXPECT_FLOAT_EQ(fogLift(0.69f, 0.0f), 1.0f);

            // Foggy by night is 1.9 against clear's 0.69, and it blows at nothing at all.
            EXPECT_FLOAT_EQ(fogLift(1.9f, 0.0f), 1.9f / 0.69f);
            EXPECT_GT(fogLift(1.9f, 0.0f), fogLift(0.69f, 0.0f)) << "a still fog is deeper than a still clear day";

            // A blizzard records 3.0 and blows at 0.9, so both halves push the same way.
            EXPECT_FLOAT_EQ(fogLift(3.0f, 0.9f), 3.0f / 0.69f * (1.0f + 0.9f * sFogWindLift));

            // The wind alone would put foggy under a rainstorm, which is the mistake the depth
            // exists to stop: rain records 0.8 and blows at 0.3.
            EXPECT_GT(fogLift(1.9f, 0.0f), fogLift(0.8f, 0.3f)) << "depth beats wind, which is why both are read";

            // A depth `fogExtinction` reads as no fog stands the clear layer, so no shader divides by
            // nought or by a negative; and a wind not above nought lifts nothing.
            for (const float none : { 0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN() })
            {
                EXPECT_EQ(fogExtinction(none, 1000.0f), 0.0f) << none;
                EXPECT_EQ(fogLift(none, 0.9f), 1.0f) << none;
            }
            EXPECT_EQ(fogLift(1.9f, -5.0f), fogLift(1.9f, 0.0f));
            EXPECT_EQ(fogLift(1.9f, std::numeric_limits<float>::quiet_NaN()), fogLift(1.9f, 0.0f));
        }

        /// The open air is measured over the same reach it closes at, and a cell that is built
        /// whole closes at nothing.
        ///
        /// **Two elements out of one number, which is why one function builds both.** How thick the
        /// air is and where it becomes opaque are the same question about how much world there is,
        /// and the game and the harness reach a weather by different routes. Each assembling these
        /// fields itself would let the game's air carry no edge, so the ring where its ground stops
        /// stays visible while a screenshot of the same hour hides it.
        ///
        /// **Asked twice rather than once**, because two numbers that happen to agree at four cells
        /// look exactly like one number until the reach moves. Doubling it halves the extinction and
        /// doubles the edge, which only one number can do.
        TEST(RtxFogTest, theOpenAirIsMeasuredOverTheSameReachItClosesAt)
        {
            const osg::Vec3f haze(0.4f, 0.5f, 0.6f);
            constexpr float cell = 8192.0f;

            const WeatherAir clear{ .mColour = haze, .mDepth = 0.69f };
            const Fog near = exteriorFog(clear, 4.0f * cell);
            EXPECT_EQ(near.mColour, haze);
            EXPECT_EQ(near.mEdge, 4.0f * cell);
            EXPECT_FLOAT_EQ(near.mExtinction, fogExtinction(0.69f, 4.0f * cell));

            // **Banked out of doors**, over an even share of the air: only a landscape is larger than
            // one bank of fog.
            EXPECT_EQ(near.mUniform, Shaders::FOG_EXTERIOR_EVEN);

            const Fog far = exteriorFog(clear, 8.0f * cell);
            EXPECT_EQ(far.mEdge, 8.0f * cell);
            EXPECT_NEAR(far.mExtinction, 0.5f * near.mExtinction, 1e-10f) << "twice the world, half the air";

            // **Clear weather in dead still air is the layer `FOG_HEIGHT` names**, which is what
            // makes every other weather a multiple of it rather than a number of its own.
            EXPECT_FLOAT_EQ(near.mLift, 1.0f);
            EXPECT_EQ(near.mWind, 0.0f);

            // The wind it was read with rides along, for the frame to point along the deck's bearing.
            const WeatherAir windy{ .mColour = haze, .mDepth = 0.69f, .mWind = 0.3f };
            const Fog open = exteriorFog(windy, 4.0f * cell);
            EXPECT_EQ(open.mWind, 0.3f);

            // A room is none of that: a fixed reach, still air, and no ring of cut ground to close
            // over however much world stands outside its walls.
            const Fog room = roomFog(haze, 0.75f);
            EXPECT_EQ(room.mColour, haze);
            EXPECT_EQ(room.mEdge, 0.0f);
            EXPECT_EQ(room.mUniform, 1.0f);
            EXPECT_NEAR(room.mExtinction, fogExtinction(0.75f, sInteriorFogReach), 1e-10f);

            // **A quasi-exterior parts from the open air in the edge alone**, which is the one
            // element of the two that is about this renderer rather than about the weather:
            // Mournhold's every wall is built, so there is no ring of cut ground to close over.
            // Everything a weather decides it keeps; read as `roomFog` it would be an even unbanked
            // medium, which closes over a sky.
            const Fog quasi = quasiExteriorFog(windy, 4.0f * cell);
            EXPECT_EQ(quasi.mEdge, 0.0f);
            EXPECT_NE(quasi.mEdge, open.mEdge) << "the one field that parts them, and it did not";
            EXPECT_EQ(quasi.mColour, open.mColour);
            EXPECT_EQ(quasi.mExtinction, open.mExtinction);
            EXPECT_EQ(quasi.mUniform, open.mUniform) << "banked as any other weather is";
            EXPECT_EQ(quasi.mLift, open.mLift) << "and standing as high";
            EXPECT_EQ(quasi.mWind, open.mWind);
        }

        /// **A weather's ramp ends at its record's factor of the reach and starts its offset of that nearer**, as
        /// MGE XE's `adjustFog` scales a distant fog: `end = max(0.875 cells, factor * end)` and
        /// `start = factor * start - offset * end`, the start being where the record's own depth puts it.
        ///
        /// Over ten cells, 81920 units, an ash storm's depth of 1.1 with 0.2 and a half:
        ///
        ///   end   = 0.2 * 81920                          = 16384
        ///   start = 0.2 * 81920 * (1 - 1.1) - 0.5 * 16384 = -1638.4 - 8192 = -9830.4
        ///   depth = 1 + 9830.4 / 16384                    = 1.6
        ///
        /// which is the record's depth and the offset summed wherever the end is the factor's own.
        TEST(RtxFogTest, aWeathersRampEndsAtItsFactorOfTheReachAndStartsItsOffsetNearer)
        {
            const osg::Vec3f haze(0.4f, 0.5f, 0.6f);
            constexpr float reach = 10.0f * 8192.0f;

            // Clear weather's one and nought leave the reach's own ramp, at every reach.
            const WeatherAir clear{ .mColour = haze, .mDepth = 0.69f };
            EXPECT_EQ(distantFogRamp(clear, reach), (FogRamp{ .mDepth = 0.69f, .mOver = reach }));
            EXPECT_EQ(distantFogRamp(clear, 2500.0f), (FogRamp{ .mDepth = 0.69f, .mOver = 2500.0f }))
                << "a reach short of the original's view is its own end";

            const WeatherAir ash{ .mColour = haze, .mDepth = 1.1f, .mDistantFactor = 0.2f, .mDistantOffset = 0.5f };
            const FogRamp storm = distantFogRamp(ash, reach);
            EXPECT_FLOAT_EQ(storm.mOver, 16384.0f);
            EXPECT_FLOAT_EQ(storm.mDepth, 1.6f);

            // Each of the two matters: the factor alone ends the ramp nearer at the record's depth, and the
            // offset alone deepens it over the whole reach.
            const FogRamp nearer
                = distantFogRamp(WeatherAir{ .mColour = haze, .mDepth = 1.1f, .mDistantFactor = 0.2f }, reach);
            EXPECT_FLOAT_EQ(nearer.mOver, 16384.0f);
            EXPECT_FLOAT_EQ(nearer.mDepth, 1.1f);
            const FogRamp deeper
                = distantFogRamp(WeatherAir{ .mColour = haze, .mDepth = 1.1f, .mDistantOffset = 0.5f }, reach);
            EXPECT_FLOAT_EQ(deeper.mOver, reach);
            EXPECT_FLOAT_EQ(deeper.mDepth, 1.6f);

            // **Never nearer than the original drew.** Over four cells the factor's end is 6553.6 units, short of
            // 7168, where the ramp ends; its start is still the factor's:
            //   start = 0.2 * 32768 * (1 - 1.1) - 0.5 * 7168 = -655.36 - 3584 = -4239.36
            //   depth = 1 + 4239.36 / 7168                   = 1.591429
            const FogRamp held = distantFogRamp(ash, 4.0f * 8192.0f);
            EXPECT_FLOAT_EQ(held.mOver, sOriginalViewDistance);
            EXPECT_FLOAT_EQ(held.mDepth, 1.591429f);

            // The air it comes to over ten cells: a depth past `deepestHalfPointDepth`, so the mean over the
            // view, `1 / (2 * 1.6)`, which `(1 - e^-x) / x` reaches at 3.0481745 — 1.86046e-4 a unit, a half-life
            // of 3726 units, where the record's depth over the reach whole halved at 36864.
            const Fog air = exteriorFog(ash, reach);
            const double x = double{ air.mExtinction } * 16384.0;
            EXPECT_NEAR((1.0 - std::exp(-x)) / x, 0.5 / 1.6, 1e-6);
            EXPECT_NEAR(air.mExtinction, 1.86046e-4f, 1e-9f);
            EXPECT_EQ(air.mEdge, reach) << "the ground stops where it did";
            EXPECT_FLOAT_EQ(air.mLift, fogLift(1.1f, 0.0f)) << "the layer stands by the record's depth, not the ramp's";

            // What a script may write past is held to MGE XE's bounds: a factor of nought is 0.001 of the
            // reach, which the original's view ends, and an offset of ten is two.
            const FogRamp least = distantFogRamp(
                WeatherAir{ .mColour = haze, .mDepth = 1.0f, .mDistantFactor = 0.0f, .mDistantOffset = 10.0f }, reach);
            EXPECT_FLOAT_EQ(least.mOver, sOriginalViewDistance);
            EXPECT_FLOAT_EQ(least.mDepth, 3.0f);

            // And no fog is no fog, whatever the record says of a far view.
            const WeatherAir none{ .mColour = haze, .mDepth = 0.0f, .mDistantFactor = 0.2f, .mDistantOffset = 0.5f };
            EXPECT_EQ(distantFogRamp(none, reach), (FogRamp{ .mDepth = 0.0f, .mOver = reach }));
            EXPECT_EQ(exteriorFog(none, reach).mExtinction, 0.0f);

            // A reach of nought, which a script's view distance may be, has no share to take: the record's
            // depth over nothing, the densest air there is.
            EXPECT_EQ(distantFogRamp(ash, 0.0f), (FogRamp{ .mDepth = 1.1f, .mOver = 0.0f }));
            EXPECT_EQ(exteriorFog(ash, 0.0f).mExtinction, std::log(2.0f));
        }
    }
}
