#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/rtx/image/colour.hpp>
#include <components/rtx/shaders/colour.h>
#include <components/rtx/shaders/look.h>
#include <components/sceneutil/util.hpp>

namespace Rtx
{
    namespace
    {
        /// The byte overload is the float curve at that byte, and not an approximation of it: every one of the
        /// 256, bit for bit. A decoder only ever gives the curve `k / 255`, which is what makes a table over `k`
        /// the same answer rather than a faster one, so a `NEAR` here would let the pictures differ by a rounding.
        TEST(RtxSrgbTest, theByteCurveIsTheFloatCurveAtEveryStoredValue)
        {
            for (std::uint32_t stored = 0; stored < 256; ++stored)
            {
                const auto byte = static_cast<std::uint8_t>(stored);
                EXPECT_EQ(toLinear(byte), toLinear(static_cast<float>(stored) / 255.0f)) << "at " << stored;
            }
        }

        /// A value that is not one of the 256 is not answered as though it were. The float overload finds the
        /// byte a value would round to and divides it back before it believes the table, so a value one place off
        /// a stored byte, or halfway between two, must come out of the curve: snapping would move the picture.
        TEST(RtxSrgbTest, aValueThatIsNotAStoredByteTakesTheCurve)
        {
            // One representable step above 127 / 255, which is as close to a stored byte as a value
            // can be without being one.
            const float justOver = std::nextafter(127.0f / 255.0f, 1.0f);
            EXPECT_NE(toLinear(justOver), toLinear(std::uint8_t{ 127 })) << "a value one place off was snapped";
            EXPECT_GT(toLinear(justOver), toLinear(std::uint8_t{ 127 })) << "the curve does not rise";

            // And halfway between two bytes, which lands strictly between their two answers.
            EXPECT_GT(toLinear(0.5f), toLinear(std::uint8_t{ 127 }));
            EXPECT_LT(toLinear(0.5f), toLinear(std::uint8_t{ 128 }));

            // A negative light's colour is `-k / 255`, which is none of the 256 and takes the
            // linear leg — the sign is what a refusal reads, and the curve is odd about nothing.
            EXPECT_EQ(toLinear(-10.0f / 255.0f), -10.0f / 255.0f / 12.92f);
        }

        /// The curve itself, anchored where it can be stated outright.
        ///
        /// **What the test above cannot say.** That one compares two spellings of the curve, so it
        /// passes whether or not either is right. These are the three points sRGB names.
        TEST(RtxSrgbTest, nothingStaysNothingAndFullStaysFull)
        {
            EXPECT_EQ(toLinear(std::uint8_t{ 0 }), 0.0f);
            EXPECT_EQ(toLinear(std::uint8_t{ 255 }), 1.0f);

            // The knee, which is the one place the curve is two rules: 10 / 255 = 0.0392 is under
            // `0.04045` and takes the linear leg, and 11 / 255 = 0.0431 is over it and takes the
            // power leg, which lands above what the linear one would have given.
            EXPECT_EQ(toLinear(std::uint8_t{ 10 }), 10.0f / 255.0f / 12.92f);
            EXPECT_GT(toLinear(std::uint8_t{ 11 }), 11.0f / 255.0f / 12.92f);
        }

        /// The byte `std::lround` held to the bytes gives, as a chain wrote it before: the same over every
        /// 257th float from −3 to 3 of either sign; a half rounded away from nought, `0.5 * 255 = 127.5`
        /// to 128; the ends; and the values no texel holds, a NaN nought and the infinities held. And
        /// every byte over 255 is that byte again, which a normal map's height is laid by.
        TEST(RtxSrgbTest, aUnitIsTheByteLroundGives)
        {
            const auto lrounded
                = [](float value) { return static_cast<std::byte>(std::clamp(std::lround(value * 255.0f), 0L, 255L)); };
            const auto most = std::bit_cast<std::uint32_t>(3.0f);
            std::uint32_t differ = 0;
            for (std::uint32_t bits = 0; bits <= most; bits += 257)
                for (const std::uint32_t sign : { 0u, 0x80000000u })
                {
                    const auto value = std::bit_cast<float>(bits | sign);
                    differ += unitByte(value) != lrounded(value) ? 1 : 0;
                }
            EXPECT_EQ(differ, 0u);

            for (std::uint32_t byte = 0; byte < 256; ++byte)
                EXPECT_EQ(unitByte(static_cast<float>(byte) / 255.0f), static_cast<std::byte>(byte));

            EXPECT_EQ(unitByte(0.5f), std::byte{ 128 });
            EXPECT_EQ(unitByte(0.0f), std::byte{ 0 });
            EXPECT_EQ(unitByte(1.0f), std::byte{ 255 });
            EXPECT_EQ(unitByte(std::numeric_limits<float>::quiet_NaN()), std::byte{ 0 });
            EXPECT_EQ(unitByte(std::numeric_limits<float>::infinity()), std::byte{ 255 });
            EXPECT_EQ(unitByte(-std::numeric_limits<float>::infinity()), std::byte{ 0 });
        }

        /// **The encoded byte off its table is the curve's**, `unitByte(toEncoded(x))`: on both sides of
        /// every byte's first float, each found here by bisection on the bits; over every 1021st float
        /// from nought to one and a half; below nought and past one, held; and a NaN nought.
        TEST(RtxSrgbTest, anEncodedByteIsTheCurvesByte)
        {
            const auto curve = [](float linear) { return unitByte(toEncoded(linear)); };
            for (std::uint32_t byte = 1; byte < 256; ++byte)
            {
                std::uint32_t low = 0;
                auto high = std::bit_cast<std::uint32_t>(1.0f);
                while (low < high)
                {
                    const std::uint32_t middle = low + (high - low) / 2;
                    if (std::to_integer<std::uint32_t>(curve(std::bit_cast<float>(middle))) >= byte)
                        high = middle;
                    else
                        low = middle + 1;
                }
                const auto first = std::bit_cast<float>(low);
                const auto before = std::bit_cast<float>(low - 1);
                EXPECT_EQ(encodedByte(first), static_cast<std::byte>(byte)) << byte;
                EXPECT_EQ(encodedByte(before), curve(before)) << byte;
            }

            std::uint32_t differ = 0;
            for (std::uint32_t bits = 0; bits <= std::bit_cast<std::uint32_t>(1.5f); bits += 1021)
            {
                const auto linear = std::bit_cast<float>(bits);
                differ += encodedByte(linear) != curve(linear) ? 1 : 0;
            }
            EXPECT_EQ(differ, 0u);

            EXPECT_EQ(encodedByte(-0.25f), std::byte{ 0 });
            EXPECT_EQ(encodedByte(2.0f), std::byte{ 255 });
            EXPECT_EQ(encodedByte(std::numeric_limits<float>::quiet_NaN()), std::byte{ 0 });
        }
    }

    namespace
    {
        /// The packing is `0xAABBGGRR`: red in the low byte.
        ///
        /// Reading it the other way round turns every candle in the game blue, which is the kind of
        /// wrong that looks deliberate.
        TEST(RtxDecodeColourTest, aColourIsRedFirstAndDecodedOutOfDisplaySpace)
        {
            EXPECT_EQ(decodeColour(0x00FFFFFF), osg::Vec3f(1.0f, 1.0f, 1.0f));
            EXPECT_EQ(decodeColour(0), osg::Vec3f(0.0f, 0.0f, 0.0f));

            const osg::Vec3f candle = decodeColour(0x000080FF);
            EXPECT_FLOAT_EQ(candle.x(), 1.0f) << "red is the low byte";
            EXPECT_EQ(candle.z(), 0.0f) << "and blue the third";

            // Mid grey is where the two spaces diverge most, so it is where skipping the decode is
            // most visible: 128 of 255 is 0.50196 encoded and
            // ((0.50196 + 0.055) / 1.055)^2.4 = 0.21586 linear.
            EXPECT_NEAR(candle.y(), 0.21586f, 1e-5f);
            EXPECT_NEAR(decodeColour(0x00808080).x(), 0.21586f, 1e-5f);
        }

        /// The colour the game hands over is the same colour, and takes the same decode.
        ///
        /// **OpenMW's own comment calls its pipeline linear and it is not**: `SceneUtil::colourFromRGB` divides a
        /// record's bytes by 255 and stops, so what settles on a light, a fog or the sky is display-encoded as
        /// the record was. The game path decodes, and must land on the same value as a screenshot's.
        TEST(RtxDecodeColourTest, aColourTheGameHasAlreadyUnpackedDecodesToTheSameLight)
        {
            for (const std::uint32_t packed : { 0x00000000u, 0x00808080u, 0x000080FFu, 0x00FFFFFFu })
                EXPECT_EQ(decodeColour(packed), decodeColour(SceneUtil::colourFromRGB(packed))) << "packed " << packed;

            // The alpha is dropped rather than carried: nothing downstream of a light has a use for
            // one, and a fog colour arrives with its own.
            EXPECT_EQ(decodeColour(osg::Vec4f(1.0f, 1.0f, 1.0f, 0.25f)), osg::Vec3f(1.0f, 1.0f, 1.0f));

            // The same mid grey, reached the other way: 128 of 255 encoded is 0.21586 linear.
            EXPECT_NEAR(decodeColour(osg::Vec4f(128.0f / 255.0f, 0.0f, 0.0f, 1.0f)).x(), 0.21586f, 1e-5f);
        }

        /// The saturation grade: one is the channel to the bit, nought the luminance, and between
        /// and past them a straight line through both that keeps the luminance.
        ///
        /// A red of `(0.8, 0.2, 0.1)` weighs `0.2126 * 0.8 + 0.7152 * 0.2 + 0.0722 * 0.1 = 0.32034`.
        /// At a half each channel is half way to that: `(0.56017, 0.26017, 0.21017)`. At two it is as
        /// far again on the other side: `(1.27966, 0.07966, -0.12034)`, and the blue, carried below
        /// nothing, is held at nought.
        TEST(RtxSaturationTest, oneKeepsTheChannelNoughtIsTheLuminanceAndTheLuminanceHolds)
        {
            const osg::Vec3f red(0.8f, 0.2f, 0.1f);
            const float luminance = red * Shaders::LUMINANCE_WEIGHTS;
            EXPECT_NEAR(luminance, 0.32034f, 1e-6f);

            const auto graded = [&](float saturation) {
                return osg::Vec3f(Shaders::saturatedChannel(red.x(), luminance, saturation),
                    Shaders::saturatedChannel(red.y(), luminance, saturation),
                    Shaders::saturatedChannel(red.z(), luminance, saturation));
            };

            // **Equal and not near**, for values that round: what the dial as shipped leaves of a
            // picture is every pixel as it was.
            for (const float channel : { 0.0f, 0.1f, 0.3333333f, 1.0f / 3.0f, 7.77f, 1.0e-30f })
                for (const float weighed : { 0.0f, 0.2f, 0.6180339f, 12.5f })
                {
                    EXPECT_EQ(Shaders::saturatedChannel(channel, weighed, 1.0f), channel)
                        << channel << " at " << weighed;
                    EXPECT_EQ(Shaders::saturatedChannel(channel, weighed, 0.0f), weighed)
                        << channel << " at " << weighed;
                }

            const osg::Vec3f half = graded(0.5f);
            EXPECT_NEAR(half.x(), 0.56017f, 1e-5f);
            EXPECT_NEAR(half.y(), 0.26017f, 1e-5f);
            EXPECT_NEAR(half.z(), 0.21017f, 1e-5f);

            const osg::Vec3f twice = graded(2.0f);
            EXPECT_NEAR(twice.x(), 1.27966f, 1e-5f);
            EXPECT_NEAR(twice.y(), 0.07966f, 1e-5f);
            EXPECT_EQ(twice.z(), 0.0f) << "a channel carried below nothing is held at nought";

            for (const float saturation : { 0.0f, 0.5f, 1.0f })
                EXPECT_NEAR(graded(saturation) * Shaders::LUMINANCE_WEIGHTS, luminance, 1e-6f)
                    << "the grade moved the luminance at " << saturation;

            EXPECT_NE(half, graded(0.25f)) << "the saturation made no difference";
        }

        /// The contrast grade: a luminance `n` stops from the key lands `n * contrast` stops from it,
        /// the key itself does not move, and a contrast of one multiplies by exactly one.
        ///
        /// Two stops over the key is `4 * 0.18 = 0.72`. At a half it lands one stop over, 0.36, so
        /// the colour is multiplied by a half; two stops under, 0.045, lands one stop under, 0.09,
        /// a multiple of two. At one and a half the two stops over become three, 1.44: twice.
        TEST(RtxContrastTest, aStopFromTheKeyBecomesContrastStopsAndTheKeyHolds)
        {
            const float key = Shaders::EXPOSURE_KEY;

            for (const float luminance : { 1.0e-6f, 0.045f, 0.18f, 0.2391f, 0.72f, 55.5f })
                EXPECT_EQ(Shaders::contrastScale(luminance, 1.0f), 1.0f) << "at " << luminance;

            for (const float contrast : { 0.5f, 0.9f, 1.5f })
                EXPECT_FLOAT_EQ(Shaders::contrastScale(key, contrast), 1.0f) << "the key moved at " << contrast;

            EXPECT_NEAR(Shaders::contrastScale(4.0f * key, 0.5f), 0.5f, 1e-6f);
            EXPECT_NEAR(Shaders::contrastScale(0.25f * key, 0.5f), 2.0f, 1e-5f);
            EXPECT_NEAR(Shaders::contrastScale(4.0f * key, 1.5f), 2.0f, 1e-5f);

            EXPECT_EQ(Shaders::contrastScale(0.0f, 0.5f), 1.0f) << "black has no ratio to take";
            EXPECT_EQ(Shaders::contrastScale(-0.01f, 0.5f), 1.0f) << "nor has less than black";
            EXPECT_EQ(Shaders::contrastScale(1.0e-39f, 0.5f), 1.0f) << "nor has a subnormal a device may flush";
        }

        /// The display gamma: a gamma of one gives every stored value back to the bit, black and
        /// white stay where they are, and a value between moves to its power of one over the gamma.
        ///
        /// At a gamma of two a quarter is lifted to its square root, a half; at a half a half is
        /// lowered to its square, a quarter.
        TEST(RtxDisplayGammaTest, oneIsTheValueTheEndsHoldAndBetweenIsThePower)
        {
            for (std::uint32_t stored = 0; stored < 256; ++stored)
            {
                const float encoded = static_cast<float>(stored) / 255.0f;
                EXPECT_EQ(Shaders::displayGamma(encoded, 1.0f), encoded) << "at " << stored;
            }

            for (const float gamma : { 0.1f, 0.5f, 2.0f, 3.0f })
            {
                EXPECT_EQ(Shaders::displayGamma(0.0f, 1.0f / gamma), 0.0f) << "black moved at " << gamma;
                EXPECT_EQ(Shaders::displayGamma(1.0f, 1.0f / gamma), 1.0f) << "white moved at " << gamma;
            }

            // What an HDR picture holds over white keeps its distance from it.
            EXPECT_EQ(Shaders::displayGamma(1.5f, 1.0f / 2.0f), 1.5f);
            EXPECT_EQ(Shaders::displayGamma(1.5f, 1.0f / 0.5f), 1.5f);

            EXPECT_FLOAT_EQ(Shaders::displayGamma(0.25f, 1.0f / 2.0f), 0.5f);
            EXPECT_FLOAT_EQ(Shaders::displayGamma(0.5f, 1.0f / 0.5f), 0.25f);
            EXPECT_GT(Shaders::displayGamma(0.25f, 1.0f / 2.0f), Shaders::displayGamma(0.25f, 1.0f / 1.5f))
                << "a greater gamma did not lift the value further";
        }

        /// **A glow blended in display values, as a share of the linear blend**, `decode(a encode(g)) / (a g)`, by
        /// hand in each of the curve's stretches. A glow card's texel of 145 at an alpha of two levels lands in the
        /// curve's straight foot, 2 × 145 / 255² = 0.0045 under 0.04045, so it decodes as itself over 12.92 and the
        /// share is `encode(g) / (12.92 g)`: 0.5686 / (12.92 × 0.2831), 0.155, the 1.1 levels over black the
        /// rasterizer draws where a linear blend draws 7.3. At an alpha of a half over a glow that encodes to 0.8,
        /// the share is `decode(0.4) / (0.5 g)`, past the foot. The ends hold: all there is the linear blend, and so
        /// is a glow of nought, where the curve is a straight line through nought; at no coverage the share is the
        /// limit. A glow past one is drawn as one.
        TEST(RtxDisplayBlendTest, aGlowBlendedInDisplayValuesIsTheShareTheCurveLeavesIt)
        {
            const float card = Shaders::decodeSrgb(145.0f / 255.0f);
            const float faint = 2.0f / 255.0f;
            EXPECT_FLOAT_EQ(Shaders::displayBlendShare(card, faint), (145.0f / 255.0f) / (12.92f * card));
            EXPECT_NEAR(Shaders::displayBlendShare(card, faint), 0.155f, 5.0e-4f);

            const float bright = Shaders::decodeSrgb(0.8f);
            EXPECT_FLOAT_EQ(Shaders::displayBlendShare(bright, 0.5f), Shaders::decodeSrgb(0.4f) / (0.5f * bright));
            EXPECT_LT(Shaders::displayBlendShare(bright, 0.5f), 1.0f) << "a blend in display values draws less";

            EXPECT_EQ(Shaders::displayBlendShare(card, 1.0f), 1.0f) << "all there is the linear blend";
            EXPECT_EQ(Shaders::displayBlendShare(0.0f, faint), 1.0f) << "a glow of nought is nought either way";
            EXPECT_FLOAT_EQ(Shaders::displayBlendShare(card, 0.0f), (145.0f / 255.0f) / (12.92f * card))
                << "at no coverage, the share's limit";
            EXPECT_EQ(Shaders::displayBlendShare(2.0f, 0.5f), Shaders::displayBlendShare(1.0f, 0.5f))
                << "a glow past one is drawn as one";
        }

        /// **The curve's grey, by hand in each of its stretches**, the offset 0.04 and the
        /// compression starting at 0.76 (`look.h`). Below the ramp's end, 3 × 0.04 = 0.12, the offset
        /// comes off in proportion: 0.06 loses 0.04 × 0.06 / 0.12 = 0.02, to 0.04. At and past it the
        /// whole offset comes off: 0.12 goes to 0.08, 0.5 to 0.46, and 0.8 to 0.76, the compression's
        /// start, where the hyperbola meets the line. Past it, 1.0 is 0.96 lifted, brought to
        /// 1 − 0.24² / (0.96 + 0.24 − 0.76) = 1 − 0.0576 / 0.44. Black stays black. Within four ulps,
        /// since 0.04 and 0.76 are not floats.
        TEST(RtxToneMapTest, aGreyLosesTheRampedOffsetAndIsBroughtUnderOnePastTheCompression)
        {
            EXPECT_EQ(Shaders::toneMapGrey(0.0f, 1.0f), 0.0f);
            EXPECT_FLOAT_EQ(Shaders::toneMapGrey(0.06f, 1.0f), 0.04f);
            EXPECT_FLOAT_EQ(Shaders::toneMapGrey(0.12f, 1.0f), 0.08f);
            EXPECT_FLOAT_EQ(Shaders::toneMapGrey(0.5f, 1.0f), 0.46f);
            EXPECT_FLOAT_EQ(Shaders::toneMapGrey(0.8f, 1.0f), 0.76f);
            EXPECT_FLOAT_EQ(Shaders::toneMapGrey(1.0f, 1.0f), static_cast<float>(1.0 - 0.0576 / 0.44));
            EXPECT_LT(Shaders::toneMapGrey(1000.0f, 1.0f), 1.0f) << "the compression reached the display's end";
        }

        /// **A headroom moves the curve's end and nothing under its start.** At a headroom of 2 the span is
        /// 2 − 0.76 = 1.24, so a grey of 1.0, 0.96 lifted, comes to 2 − 1.24² / (0.96 + 1.24 − 0.76), where SDR
        /// brings it to 0.869. What stands under 0.76 is SDR's to the bit.
        TEST(RtxToneMapTest, aHeadroomMovesTheCurvesEndAlone)
        {
            for (const float level : { 0.0f, 0.06f, 0.12f, 0.5f, 0.79f })
                EXPECT_EQ(Shaders::toneMapGrey(level, 2.0f), Shaders::toneMapGrey(level, 1.0f)) << level;

            EXPECT_FLOAT_EQ(Shaders::toneMapGrey(1.0f, 2.0f), static_cast<float>(2.0 - 1.24 * 1.24 / 1.44));
            EXPECT_GT(Shaders::toneMapGrey(4.0f, 4.0f), Shaders::toneMapGrey(4.0f, 2.0f));
            EXPECT_GT(Shaders::toneMapGrey(4.0f, 2.0f), 1.0f) << "a light held under white";
            EXPECT_LT(Shaders::toneMapGrey(1000.0f, 2.0f), 2.0f) << "the compression reached the display's end";
        }

        /// **An HDR picture read back stands where SDR's curve puts it**: brought under the display's headroom and then
        /// under what is left of the way, a peak is where one curve to white brings it, at any headroom.
        TEST(RtxToneMapTest, theTwoCurvesOfAnHdrReadComposeToSdrs)
        {
            for (const float headroom : { 1.1f, 2.0f, 4.9f, 50.0f })
                for (const float peak : { 0.77f, 1.0f, 2.5f, 40.0f })
                {
                    const float held = Shaders::toneBrought(peak, headroom);
                    EXPECT_NEAR(Shaders::toneBrought(held, Shaders::sdrHeadroomOf(headroom)),
                        Shaders::toneBrought(peak, 1.0f), 2.0e-5f)
                        << peak << " at a headroom of " << headroom;
                }
        }

        /// **The PQ curve at the figures ITU-R BT.2408 and ST 2084 print**: 100 nits is 50.8% of the signal, 203 nits
        /// 58.1%, 1000 nits 75.2%, and 10000 nits all of it. Black is under a ten-bit step.
        TEST(RtxPqTest, theSignalIsTheStandardsOwn)
        {
            EXPECT_NEAR(Shaders::encodePq(100.0f / Shaders::PQ_PEAK_NITS), 0.5081f, 5.0e-5f);
            EXPECT_NEAR(Shaders::encodePq(203.0f / Shaders::PQ_PEAK_NITS), 0.5807f, 5.0e-5f);
            EXPECT_NEAR(Shaders::encodePq(1000.0f / Shaders::PQ_PEAK_NITS), 0.7518f, 5.0e-5f);
            EXPECT_FLOAT_EQ(Shaders::encodePq(1.0f), 1.0f);
            EXPECT_LT(Shaders::encodePq(0.0f), 1.0f / 1023.0f);
        }

        /// **Rec. 2020 out of Rec. 709, derived from the two standards' primaries**: a space's matrix to XYZ has its
        /// primaries for columns, each scaled so that they sum to D65, and the conversion is one through the other's
        /// inverse. Each row sums to one, so a grey stays the grey it was.
        TEST(RtxRec2020Test, theMatrixIsThePrimariesOwn)
        {
            using Row = std::array<double, 3>;
            using Matrix = std::array<Row, 3>;
            const auto inverse = [](const Matrix& m) {
                const auto minor = [&](const std::size_t r, const std::size_t c) {
                    const std::size_t r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3;
                    return m[r1][c1] * m[r2][c2] - m[r1][c2] * m[r2][c1];
                };
                const double determinant = m[0][0] * minor(0, 0) + m[0][1] * minor(0, 1) + m[0][2] * minor(0, 2);
                Matrix out{};
                for (std::size_t r = 0; r < 3; ++r)
                    for (std::size_t c = 0; c < 3; ++c)
                        out[r][c] = minor(c, r) / determinant;
                return out;
            };
            const auto toXyz = [&](const std::array<std::array<double, 2>, 3>& primaries) {
                Matrix columns{};
                for (std::size_t c = 0; c < 3; ++c)
                {
                    const auto [x, y] = primaries[c];
                    columns[0][c] = x / y;
                    columns[1][c] = 1.0;
                    columns[2][c] = (1.0 - x - y) / y;
                }
                const Row white{ 0.3127 / 0.3290, 1.0, (1.0 - 0.3127 - 0.3290) / 0.3290 };
                const Matrix back = inverse(columns);
                for (std::size_t c = 0; c < 3; ++c)
                {
                    const double scale = back[c][0] * white[0] + back[c][1] * white[1] + back[c][2] * white[2];
                    for (Row& row : columns)
                        row[c] *= scale;
                }
                return columns;
            };
            const Matrix from = toXyz({ { { 0.640, 0.330 }, { 0.300, 0.600 }, { 0.150, 0.060 } } });
            const Matrix into = inverse(toXyz({ { { 0.708, 0.292 }, { 0.170, 0.797 }, { 0.131, 0.046 } } }));

            const std::array<Shaders::vec3, 3> rows{ Shaders::REC2020_RED, Shaders::REC2020_GREEN,
                Shaders::REC2020_BLUE };
            for (std::int32_t r = 0; r < 3; ++r)
            {
                const auto row = static_cast<std::size_t>(r);
                for (std::int32_t c = 0; c < 3; ++c)
                {
                    const auto column = static_cast<std::size_t>(c);
                    const double expected = into[row][0] * from[0][column] + into[row][1] * from[1][column]
                        + into[row][2] * from[2][column];
                    EXPECT_NEAR(rows[row][c], expected, 1.0e-7) << r << ", " << c;
                }
                EXPECT_NEAR(rows[row][0] + rows[row][1] + rows[row][2], 1.0f, 2.0e-7f);
            }

            const Shaders::vec3 red = Shaders::rec2020Of(Shaders::vec3(1.0f, 0.0f, 0.0f));
            EXPECT_EQ(red[0], Shaders::REC2020_RED[0]);
            EXPECT_EQ(red[1], Shaders::REC2020_GREEN[0]);
            EXPECT_EQ(red[2], Shaders::REC2020_BLUE[0]);
        }

        /// **YCoCg, by hand, and back.** Red `(1, 0, 0)` is `(1/4, 1/2, -1/4)`, green `(0, 1, 0)` is
        /// `(1/2, 0, 1/2)` and blue `(0, 0, 1)` is `(1/4, -1/2, -1/4)`: luma `(R + 2G + B) / 4` and the
        /// two differences. A grey has no chroma, and its luma is itself. Every coefficient is a power of
        /// two, so a colour of quarters goes there and back to the bit.
        TEST(RtxYcocgTest, theAxesAreLumaAndTwoDifferencesAndTheWayBackIsExact)
        {
            EXPECT_EQ(Shaders::ycocgOf(osg::Vec3f(1.0f, 0.0f, 0.0f)), osg::Vec3f(0.25f, 0.5f, -0.25f));
            EXPECT_EQ(Shaders::ycocgOf(osg::Vec3f(0.0f, 1.0f, 0.0f)), osg::Vec3f(0.5f, 0.0f, 0.5f));
            EXPECT_EQ(Shaders::ycocgOf(osg::Vec3f(0.0f, 0.0f, 1.0f)), osg::Vec3f(0.25f, -0.5f, -0.25f));
            EXPECT_EQ(Shaders::ycocgOf(osg::Vec3f(0.75f, 0.75f, 0.75f)), osg::Vec3f(0.75f, 0.0f, 0.0f));

            const osg::Vec3f quarters(0.25f, 1.5f, 0.75f);
            EXPECT_EQ(Shaders::rgbOfYcocg(Shaders::ycocgOf(quarters)), quarters);
        }
    }
}
