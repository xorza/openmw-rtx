#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <apps/rtxtool/compare.hpp>
#include <apps/rtxtool/instruments/jsontext.hpp>
#include <apps/rtxtool/instruments/png.hpp>
#include <apps/rtxtool/model/pictureshelf.hpp>
#include <apps/rtxtool/noise.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/result.hpp>
#include <components/testing/util.hpp>

namespace RtxTool
{
    namespace
    {
        /// A picture of one flat colour at an eight-bit `level`, so a test can then move exactly the
        /// pixels it means to.
        PngImage flat(std::uint32_t width, std::uint32_t height, std::uint8_t level)
        {
            return PngImage(width, height,
                std::vector<std::uint16_t>(
                    std::size_t{ width } * height * 4, static_cast<std::uint16_t>(level * sSamplesPerLevel)));
        }

        std::uint16_t& sampleAt(PngImage& image, std::uint32_t x, std::uint32_t y, std::size_t channel)
        {
            return image.getSamples()[(std::size_t{ y } * image.getWidth() + x) * 4 + channel];
        }

        void setLevel(PngImage& image, std::uint32_t x, std::uint32_t y, std::size_t channel, std::uint8_t level)
        {
            sampleAt(image, x, y, channel) = static_cast<std::uint16_t>(level * sSamplesPerLevel);
        }

        /// **A shot is refused against the directory it writes**, however the two are spelled: the pictures
        /// land over their references before either is read. Another directory, one that does not exist
        /// yet, and no `--against` at all are not. **In a directory of this run's own**, because one
        /// shared by name was removed under this test by another copy of the binary running beside it.
        TEST(RtxCompareTest, aRunIsNotComparedAgainstWhatItWrites)
        {
            const std::filesystem::path root = TestingOpenMW::currentTestDirPath();
            std::filesystem::create_directories(root / "shot");
            std::filesystem::create_directories(root / "before");

            const Result<void, std::string> itself = checkAgainst(root / "shot", root / "shot");
            ASSERT_FALSE(itself.isOk()) << "a run compared against the directory it writes";
            EXPECT_EQ(itself.error(),
                "--against=" + Files::pathToUnicodeString(root / "shot")
                    + " is where this run writes; name another --out");
            EXPECT_FALSE(checkAgainst(root / "shot", root / "before" / ".." / "shot").isOk())
                << "one directory spelled two ways";
            EXPECT_TRUE(checkAgainst(root / "shot", root / "before").isOk());
            EXPECT_TRUE(checkAgainst(root / "shot", root / "missing").isOk())
                << "a reference nobody wrote has nothing to overwrite";
            EXPECT_TRUE(checkAgainst(root / "shot", {}).isOk());

            // **A folder not made yet is still where the run writes**: it is made where the run is hosted, after
            // this is asked.
            EXPECT_FALSE(checkAgainst(root / "unmade", root / "unmade").isOk());
            EXPECT_FALSE(checkAgainst(root / "unmade", root / "before" / ".." / "unmade").isOk());
            EXPECT_TRUE(checkAgainst(root / "unmade", root / "before").isOk());
            EXPECT_FALSE(std::filesystem::exists(root / "unmade"));
        }

        /// The whole of what the report says, on a picture whose differences are counted by hand.
        ///
        /// Ten by ten is a hundred pixels, so one pixel is exactly one percent and the fraction has
        /// nothing rounded in it.
        TEST(RtxCompareTest, aDifferenceIsCountedInPixelsAndMeasuredInChannels)
        {
            const PngImage before = flat(10, 10, 100);
            PngImage after = before;

            EXPECT_TRUE(compareFrames(before, after).same());
            EXPECT_EQ(compareFrames(before, after).mTotal, 100u);

            // One pixel, off by two in green; and a second off by thirty-seven in red, which is what
            // the worst has to come back as.
            setLevel(after, 3, 4, 1, 102);
            setLevel(after, 7, 1, 0, 63);

            const FrameDifference difference = compareFrames(before, after);
            EXPECT_FALSE(difference.same());
            EXPECT_FALSE(difference.mMismatched);
            EXPECT_EQ(difference.mDiffering, 2u);
            EXPECT_EQ(difference.mTotal, 100u);
            EXPECT_EQ(difference.mWorst, 37u);
            EXPECT_DOUBLE_EQ(difference.getPercent(), 2.0);
        }

        /// **Colour only, and the reason is that alpha is not the picture.** The tone curve writes a
        /// constant there; a change confined to it is one nobody can see, and counting it would put
        /// a magnitude on a frame that is identical.
        TEST(RtxCompareTest, alphaIsNotPartOfWhatThePictureLooksLike)
        {
            const PngImage before = flat(4, 4, 200);
            PngImage after = before;
            for (std::uint32_t y = 0; y < 4; ++y)
                for (std::uint32_t x = 0; x < 4; ++x)
                    setLevel(after, x, y, 3, 0);

            EXPECT_TRUE(compareFrames(before, after).same());
        }

        /// **The error a noise measure reads**, on a hundred pixels whose errors are set by hand: 90 at
        /// nought, 8 at 4 (in green), one at 20 (in blue) and one at 155 (red at 255 over 100). The mean is
        /// (8 × 4 + 20 + 155) / 100 = 2.07; ninety-eight are within 4 and ninety-nine within 20, so the
        /// 99th percentile is 20: the one pixel at 155 is the percentile's to leave out and the mean's to
        /// carry. A pixel that differs in alpha alone counts nothing.
        TEST(RtxCompareTest, anErrorIsItsMeanAndTheLevelNinetyNinePixelsInAHundredAreWithin)
        {
            const PngImage reference = flat(10, 10, 100);
            PngImage picture = reference;
            for (std::uint32_t x = 0; x < 8; ++x)
                setLevel(picture, x, 0, 1, 96);
            setLevel(picture, 0, 1, 2, 120);
            setLevel(picture, 1, 1, 0, 255);
            setLevel(picture, 2, 1, 3, 0);

            EXPECT_EQ(measureError(reference, reference).mMean, 0.0);
            EXPECT_EQ(measureError(reference, reference).mP99, 0.0);

            const PictureError error = measureError(picture, reference);
            EXPECT_FALSE(error.mMismatched);
            EXPECT_DOUBLE_EQ(error.mMean, (8.0 * 4.0 + 20.0 + 155.0) / 100.0);
            EXPECT_EQ(error.mP99, 20.0);

            // **A mean stands between the levels, and its error is kept there**: a mean 129 samples
            // over the frame, of the 257 a level is, reads as `129 / 257` = 0.502 of a level, where a
            // mean rounded to a byte read as nought or one.
            PngImage between = reference;
            for (std::uint16_t& sample : between.getSamples())
                sample = static_cast<std::uint16_t>(sample + 129);
            const PictureError half = measureError(reference, between);
            EXPECT_DOUBLE_EQ(half.mMean, 129.0 / 257.0);
            EXPECT_DOUBLE_EQ(half.mP99, 129.0 / 257.0);

            EXPECT_TRUE(measureError(picture, flat(10, 9, 100)).mMismatched);
            EXPECT_TRUE(measureError(PngImage(0, 0, {}), reference).mMismatched);
        }

        /// **A firefly is four times the truth's light and a spark's worth over it.** A grey's light is its
        /// decoded level. On a hundred pixels of the truth at level 100 (light 0.12744): level 255 (light
        /// 1) stands 7.8 times over, a firefly; level 180 (0.45641) 3.58 times, under four, not one. Over a
        /// truth at level 2 (0.000607), level 9 (0.002732) stands 4.5 times over but only 0.0021 above,
        /// under the floor of a level-16 grey's 0.00518, a dark speck; level 60 (0.04519) is far over and
        /// far above, a firefly. Two in a hundred is 20 in a thousand. Two sizes have nothing to count.
        TEST(RtxCompareTest, aFireflyIsFourTimesTheTruthsLightAndASparkOverIt)
        {
            PngImage reference = flat(10, 10, 100);
            PngImage picture = reference;
            const auto grey = [](PngImage& image, std::uint32_t x, std::uint8_t level) {
                for (std::size_t channel = 0; channel < 3; ++channel)
                    setLevel(image, x, 0, channel, level);
            };
            grey(picture, 0, 255);
            grey(picture, 1, 180);
            grey(reference, 2, 2);
            grey(picture, 2, 9);
            grey(reference, 3, 2);
            grey(picture, 3, 60);

            EXPECT_DOUBLE_EQ(fireflyShare(reference, reference).value(), 0.0);
            EXPECT_DOUBLE_EQ(fireflyShare(picture, reference).value(), 20.0);
            EXPECT_FALSE(fireflyShare(picture, flat(10, 9, 100)).has_value());
        }

        /// **A bias is the difference that survives the blur.** A constant offset survives whole, the
        /// picture's edge held; one pixel 127 apart in the middle of a 21 by 21 picture spreads its 127
        /// over the kernel and comes back as `127 / 441` = 0.288 of a level on average, the kernel lying
        /// inside the picture; and a checkerboard 127 either side of the reference is noise at the
        /// finest scale, gone at `sNoiseBiasBlur` and whole under a blur a tenth of a pixel wide.
        TEST(RtxCompareTest, aBiasIsTheDifferenceThatSurvivesTheBlur)
        {
            const PngImage reference = flat(21, 21, 128);
            EXPECT_EQ(blurredDifference(reference, reference, sNoiseBiasBlur), 0.0);

            PngImage offset = reference;
            for (std::uint32_t y = 0; y < 21; ++y)
                for (std::uint32_t x = 0; x < 21; ++x)
                    setLevel(offset, x, y, 1, 132);
            EXPECT_NEAR(*blurredDifference(offset, reference, sNoiseBiasBlur), 4.0, 1e-4);

            PngImage impulse = reference;
            setLevel(impulse, 10, 10, 0, 255);
            EXPECT_NEAR(*blurredDifference(impulse, reference, sNoiseBiasBlur), 127.0 / 441.0, 1e-4);

            PngImage checker = reference;
            for (std::uint32_t y = 0; y < 21; ++y)
                for (std::uint32_t x = 0; x < 21; ++x)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        setLevel(checker, x, y, channel, (x + y) % 2 == 0 ? 255 : 1);
            EXPECT_LT(*blurredDifference(checker, reference, sNoiseBiasBlur), 1.0);
            EXPECT_NEAR(*blurredDifference(checker, reference, 0.1f), 127.0, 1e-3);

            EXPECT_FALSE(blurredDifference(reference, flat(21, 20, 128), sNoiseBiasBlur).has_value());
            EXPECT_FALSE(blurredDifference(PngImage(0, 0, {}), reference, sNoiseBiasBlur).has_value());
        }

        /// **Each rule on the four differences that tell them apart**: none, one level on one pixel
        /// (`sDenoiserNoiseLevels`, the card's under the wavelet), two levels (one past it), and no
        /// reference. Exact takes only the first; Denoised takes the one level as well; Hashed is
        /// measured and never judged, whatever the picture did.
        TEST(RtxCompareTest, eachPictureIsHeldToItsOwnRule)
        {
            const PngImage before = flat(4, 4, 100);
            PngImage oneLevel = before;
            setLevel(oneLevel, 1, 2, 0, 101);
            PngImage twoLevels = before;
            setLevel(twoLevels, 1, 2, 0, 102);

            const FrameDifference none = compareFrames(before, before);
            const FrameDifference one = compareFrames(before, oneLevel);
            const FrameDifference two = compareFrames(before, twoLevels);
            const FrameDifference missing = compareFrames(before, PngImage(0, 0, {}));
            ASSERT_EQ(one.mWorst, sDenoiserNoiseLevels);
            ASSERT_EQ(two.mWorst, sDenoiserNoiseLevels + 1);

            struct Case
            {
                PictureRule mRule;
                PictureVerdict mNone;
                PictureVerdict mOne;
                PictureVerdict mTwo;
                PictureVerdict mMissing;
            };
            constexpr Case sCases[] = {
                { PictureRule::Denoised, PictureVerdict::Same, PictureVerdict::WithinDenoiserNoise,
                    PictureVerdict::Moved, PictureVerdict::NoReference },
                { PictureRule::Hashed, PictureVerdict::Measured, PictureVerdict::Measured, PictureVerdict::Measured,
                    PictureVerdict::Measured },
            };

            for (const Case& expected : sCases)
            {
                SCOPED_TRACE(static_cast<std::int32_t>(expected.mRule));
                EXPECT_EQ(judgePicture(none, expected.mRule), expected.mNone);
                EXPECT_EQ(judgePicture(one, expected.mRule), expected.mOne);
                EXPECT_EQ(judgePicture(two, expected.mRule), expected.mTwo);
                EXPECT_EQ(judgePicture(missing, expected.mRule), expected.mMissing);
            }
        }

        /// Two sizes are not a delta, and neither is a reference that was never written.
        TEST(RtxCompareTest, nothingToSubtractIsSaidRatherThanCountedAsZero)
        {
            const PngImage before = flat(10, 10, 100);

            EXPECT_TRUE(compareFrames(before, flat(10, 9, 100)).mMismatched);
            EXPECT_TRUE(compareFrames(before, PngImage(0, 0, {})).mMismatched);
            EXPECT_TRUE(compareFrames(PngImage(0, 0, {}), before).mMismatched);

            // And a mismatch is never `same`, which is what the exit status is built on.
            EXPECT_FALSE(compareFrames(before, PngImage(0, 0, {})).same());
        }

        void writeTo(const std::filesystem::path& file, const PngImage& image)
        {
            std::filesystem::create_directories(file.parent_path());
            const Result<void, std::string> written
                = writePng(file, image.getWidth(), image.getHeight(), image.getSamples());
            ASSERT_TRUE(written.isOk()) << written.error();
        }

        /// **The exit status of `shot --against`, case by case**, over pictures a run kept and
        /// references written to a directory, which the comparison reads. A picture moved by one level fails under
        /// `Exact` and passes under `Denoised`; a hashed picture is measured and never fails; a
        /// picture with no reference, or a reference with no picture, fails; one failure among
        /// passes fails the run; no reference directory passes without reading anything; and a
        /// comparison asked for over no pictures fails, because it compared nothing.
        TEST(RtxCompareTest, aRunIsJudgedPictureByPictureAndFailsOnWhatItCannotCompare)
        {
            const std::filesystem::path root = TestingOpenMW::currentTestDirPath();
            const std::filesystem::path wrote = root / "wrote";
            const std::filesystem::path against = root / "against";

            const PngImage before = flat(4, 4, 100);
            PngImage oneLevel = before;
            setLevel(oneLevel, 1, 2, 0, 101);
            PngImage moved = before;
            setLevel(moved, 3, 3, 1, 140);

            PictureShelf drawn;
            const auto draw = [&](const std::string& name, const PngImage& image) {
                drawn.keep(wrote / name, image.getWidth(), image.getHeight(), image.getSamples());
            };

            writeTo(against / "same.png", before);
            draw("same.png", before);
            writeTo(against / "one-level.png", before);
            draw("one-level.png", oneLevel);
            writeTo(against / "moved.png", before);
            draw("moved.png", moved);
            draw("no-reference.png", before);
            writeTo(against / "not-drawn.png", before);

            struct Case
            {
                std::vector<WrittenPicture> mPictures;
                ExitStatus mStatus;
                const char* mWhat;
            };
            const Case cases[] = {
                { { { "same.png", PictureRule::Denoised } }, ExitStatus::Passed, "the same picture" },
                { { { "one-level.png", PictureRule::Denoised } }, ExitStatus::Passed,
                    "one level under the denoiser's rule" },
                { { { "moved.png", PictureRule::Denoised } }, ExitStatus::Differed,
                    "forty levels under the denoiser's rule" },
                { { { "moved.png", PictureRule::Hashed } }, ExitStatus::Passed, "a hashed picture that moved" },
                { { { "no-reference.png", PictureRule::Denoised } }, ExitStatus::Failed,
                    "a picture with no reference" },
                { { { "not-drawn.png", PictureRule::Denoised } }, ExitStatus::Failed, "a reference with no picture" },
                { { { "same.png", PictureRule::Denoised }, { "moved.png", PictureRule::Denoised } },
                    ExitStatus::Differed, "one moved picture among the same" },
                { { { "moved.png", PictureRule::Denoised }, { "no-reference.png", PictureRule::Denoised } },
                    ExitStatus::Failed, "a moved picture beside one with nothing to compare against" },
                { {}, ExitStatus::Failed, "nothing to compare" },
            };
            for (const Case& expected : cases)
                EXPECT_EQ(compareRuns(drawn, wrote, against, expected.mPictures), expected.mStatus) << expected.mWhat;

            const std::vector<WrittenPicture> moving = { { "moved.png", PictureRule::Denoised } };
            EXPECT_EQ(compareRuns(drawn, wrote, {}, moving), ExitStatus::Passed)
                << "no reference directory asks for no comparison";

            // **A picture the run did not keep fails as one not drawn**, as a run that ended before
            // the stop that writes it leaves it; and a picture is found under the folder it was
            // written to and no other.
            const std::vector<WrittenPicture> same = { { "same.png", PictureRule::Denoised } };
            EXPECT_EQ(compareRuns(PictureShelf(), wrote, against, same), ExitStatus::Failed)
                << "a picture this run did not draw";
            EXPECT_EQ(compareRuns(drawn, root / "elsewhere", against, same), ExitStatus::Failed)
                << "a picture drawn into another folder";
        }

        /// A picture of `width` by `height` whose every pixel is `base`, but for the first `count`
        /// pixels, which are `base + raised` in every colour channel.
        PngImage raisedAt(
            std::uint32_t width, std::uint32_t height, std::uint8_t base, std::size_t count, std::uint8_t raised)
        {
            PngImage image = flat(width, height, base);
            for (std::size_t pixel = 0; pixel < count; ++pixel)
                for (std::size_t channel = 0; channel < 3; ++channel)
                    image.getSamples()[pixel * 4 + channel]
                        = static_cast<std::uint16_t>((base + raised) * sSamplesPerLevel);
            return image;
        }

        /// `base` levels everywhere and `base + raised` over the `width` by `height` block at `x`, `y`.
        PngImage raisedBlock(PngImage image, std::uint8_t base, std::uint32_t x, std::uint32_t y, std::uint32_t width,
            std::uint32_t height, std::uint8_t raised)
        {
            for (std::uint32_t row = y; row < y + height; ++row)
                for (std::uint32_t column = x; column < x + width; ++column)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        image.getSamples()[(std::size_t{ row } * image.getWidth() + column) * 4 + channel]
                            = static_cast<std::uint16_t>((base + raised) * sSamplesPerLevel);
            return image;
        }

        /// **The worst tile is the frame's noisiest, whatever its bar stands at there.** A 4 by 15 picture is cut into
        /// tiles 2 on a side (15 over `sNoiseTileRows`, rounded up): two across and eight down, the last a row high.
        /// The frame stands 8 off its mean on the tile at (2, 6), where the bar stands at nought, and 9 off on the
        /// tile at (0, 0), where the bar stands 9 off too: (0, 0) is the worst, at 9 beside the bar's 9, and not
        /// (2, 6), which stands furthest past its bar. Raised to 10 on the two pixels of the row the edge cut, that
        /// tile is the worst at their mean, 10, and not at a quarter of it. Pictures of two sizes have no tile to
        /// compare.
        TEST(RtxCompareTest, theWorstTileIsTheFramesNoisiest)
        {
            const PngImage mean = flat(4, 15, 100);
            const PngImage frame = raisedBlock(raisedBlock(mean, 100, 2, 6, 2, 2, 8), 100, 0, 0, 2, 2, 9);
            const PngImage bar = raisedBlock(mean, 100, 0, 0, 2, 2, 9);

            const std::optional<TileNoise> worst = worstTile(frame, mean, bar, mean);
            ASSERT_TRUE(worst.has_value());
            EXPECT_EQ(worst->mX, 0u);
            EXPECT_EQ(worst->mY, 0u);
            EXPECT_EQ(worst->mSide, 2u);
            EXPECT_DOUBLE_EQ(worst->mNoise, 9.0);
            EXPECT_DOUBLE_EQ(worst->mBarNoise, 9.0);

            const std::optional<TileNoise> edge = worstTile(raisedBlock(frame, 100, 0, 14, 2, 1, 10), mean, bar, mean);
            ASSERT_TRUE(edge.has_value());
            EXPECT_EQ(edge->mX, 0u);
            EXPECT_EQ(edge->mY, 14u);
            EXPECT_DOUBLE_EQ(edge->mNoise, 10.0) << "the cut tile's mean over its own pixels";

            EXPECT_FALSE(worstTile(frame, mean, bar, flat(4, 14, 100)).has_value());
        }

        /// **The exit status of `noise`, case by case**, over the five pictures a place writes. The
        /// frame stands from its mean by the error of `frame` against a flat 100; the bar from its
        /// limit by `bar` against the same. On a 10 by 10 picture:
        /// - every pixel 2 off against the bar's 2: mean 2 against 2, p99 2 against 2, as clean;
        /// - every pixel 3 off against 2: the mean is worse, noisier;
        /// - two pixels 10 off against every pixel 1: mean 0.2 against 1, but the 99th of 100 pixels
        ///   is 10 against 1, noisier, which the mean alone would pass;
        /// - a picture not written, and a picture of another size, fail as not measured;
        /// - no place at all fails, because nothing was measured.
        TEST(RtxCompareTest, aFrameIsAsCleanAsItsBarOnlyByTheMeanAndThe99thPercentileBoth)
        {
            const std::filesystem::path root = TestingOpenMW::currentTestDirPath();
            const PngImage limit = flat(10, 10, 100);

            PictureShelf drawn;
            const auto draw = [&](const std::string& name, const std::string_view suffix, const PngImage& image) {
                drawn.keep(root / (name + std::string(suffix) + ".png"), image.getWidth(), image.getHeight(),
                    image.getSamples());
            };
            const auto place = [&](const std::string& name, const PngImage& frame, const PngImage& bar) {
                draw(name, "", frame);
                draw(name, sNoiseMeanSuffix, limit);
                draw(name, sNoiseBarSuffix, bar);
                draw(name, sNoiseBarLimitSuffix, limit);
                draw(name, sNoiseReferenceSuffix, limit);
            };

            place("clean", raisedAt(10, 10, 100, 100, 2), raisedAt(10, 10, 100, 100, 2));
            place("noisier-mean", raisedAt(10, 10, 100, 100, 3), raisedAt(10, 10, 100, 100, 2));
            place("noisier-tail", raisedAt(10, 10, 100, 2, 10), raisedAt(10, 10, 100, 100, 1));
            draw("missing", "", limit);
            draw("missing", sNoiseMeanSuffix, limit);
            draw("missing", sNoiseBarSuffix, limit);
            draw("missing", sNoiseReferenceSuffix, limit);
            place("other-size", flat(10, 9, 100), limit);

            std::vector<NoiseFigures> measured;
            const auto judge = [&](const std::vector<std::string>& names) {
                std::vector<NoiseSide> places;
                places.reserve(names.size());
                for (const std::string& name : names)
                    places.push_back(NoiseSide{ .mPlace = name, .mFrame = name, .mBar = name, .mReference = name });
                measured.clear();
                return judgeNoise(drawn, root, places, 16, measured);
            };
            EXPECT_EQ(judge({ "clean" }), ExitStatus::Passed);
            // **What a place measured is handed back as its line printed it**: the frame and the bar
            // each 2 off their limits everywhere, and every picture's mean 100, the reference's too,
            // so neither stands off it and the frame's no pixel is four times it.
            ASSERT_EQ(measured.size(), 1u);
            EXPECT_EQ(measured[0].mPlace, "clean");
            EXPECT_DOUBLE_EQ(measured[0].mNoise.mMean, 2.0);
            EXPECT_DOUBLE_EQ(measured[0].mNoise.mP99, 2.0);
            EXPECT_DOUBLE_EQ(measured[0].mBarNoise.mMean, 2.0);
            EXPECT_DOUBLE_EQ(measured[0].mBias, 0.0);
            EXPECT_DOUBLE_EQ(measured[0].mFireflies, 0.0);
            EXPECT_TRUE(measured[0].clean());
            EXPECT_EQ(judge({ "noisier-mean" }), ExitStatus::Differed);
            ASSERT_EQ(measured.size(), 1u);
            EXPECT_FALSE(measured[0].clean());
            EXPECT_EQ(judge({ "noisier-tail" }), ExitStatus::Differed) << "a tail the mean hides";
            EXPECT_EQ(judge({ "missing" }), ExitStatus::Failed);
            EXPECT_TRUE(measured.empty()) << "a place not measured was handed back";
            EXPECT_EQ(judge({ "other-size" }), ExitStatus::Failed);
            EXPECT_EQ(judge({ "clean", "noisier-tail" }), ExitStatus::Differed) << "one noisier place among clean ones";
            EXPECT_EQ(judge({}), ExitStatus::Failed) << "nothing measured";

            // **A side reads its frame under its own name, and its bar and its reference under the
            // ones it names**: the frame 3 off, noisier than its own bar 2 off, is as clean as a
            // looser bar 4 off, against another side's reference as well as against its bar's; and
            // a bar, a reference or a frame no side wrote is not measured.
            place("loose", limit, raisedAt(10, 10, 100, 100, 4));
            const auto against = [&](const std::string& frame, const std::string& bar, const std::string& reference) {
                const std::array places{ NoiseSide{
                    .mPlace = "side", .mFrame = frame, .mBar = bar, .mReference = reference } };
                std::vector<NoiseFigures> sideMeasured;
                return judgeNoise(drawn, root, places, 16, sideMeasured);
            };
            EXPECT_EQ(against("noisier-mean", "noisier-mean", "noisier-mean"), ExitStatus::Differed);
            EXPECT_EQ(against("noisier-mean", "loose", "loose"), ExitStatus::Passed);
            EXPECT_EQ(against("noisier-mean", "loose", "clean"), ExitStatus::Passed) << "another side's reference";
            EXPECT_EQ(against("noisier-mean", "nowhere", "loose"), ExitStatus::Failed) << "a bar no side wrote";
            EXPECT_EQ(against("noisier-mean", "loose", "nowhere"), ExitStatus::Failed) << "a reference no side wrote";
            EXPECT_EQ(against("nowhere", "loose", "loose"), ExitStatus::Failed) << "a frame no side wrote";

            // **The record holds each side's places as measured, the first side first**, and a name
            // that is no plain word stays one string.
            const std::filesystem::path record = root / sNoiseRecord;
            const std::array sides{
                std::vector<NoiseFigures>{ NoiseFigures{ .mPlace = "a\"b",
                    .mNoise = { .mMean = 1.0, .mP99 = 2.0 },
                    .mBarNoise = { .mMean = 1.5, .mP99 = 2.0 },
                    .mBias = 0.25,
                    .mBarBias = 0.125,
                    .mFireflies = 0.5,
                    .mWorstTile = { .mX = 8, .mY = 16, .mSide = 8, .mNoise = 2.5, .mBarNoise = 1.25 } } },
                std::vector<NoiseFigures>{}
            };
            ASSERT_TRUE(writeNoiseRecord(record, sides).isOk());
            std::ostringstream read;
            read << std::ifstream(record).rdbuf();
            EXPECT_EQ(read.str(),
                "{\"sides\": [\n  [\n    {\"place\": \"a\\\"b\", \"mean\": 1.0000, \"p99\": 2.0000, "
                "\"barMean\": 1.5000, \"barP99\": 2.0000, \"bias\": 0.2500, \"barBias\": 0.1250, "
                "\"fireflies\": 0.5000, \"tileX\": 8, \"tileY\": 16, \"tileMean\": 2.5000, \"tileBarMean\": 1.2500, "
                "\"clean\": true}\n  ],\n  [\n  ]\n]}\n");
            EXPECT_EQ(jsonNumber(std::numeric_limits<double>::quiet_NaN(), 4), "null")
                << "a figure of no samples, which JSON has no number for";
            EXPECT_EQ(jsonNumber(std::numeric_limits<double>::infinity(), 4), "null");
            EXPECT_EQ(jsonNumber(1.0 / 3.0, 2), "0.33");
            EXPECT_EQ(jsonNumber(1.0 / 3.0, 4), "0.3333");
            EXPECT_EQ(jsonSignificant(123456789.0, 6), "1.23457e+08");
            EXPECT_EQ(jsonSignificant(0.000123456789, 3), "0.000123");
            EXPECT_EQ(jsonSignificant(-std::numeric_limits<double>::infinity(), 6), "null");

            const PictureError tail = measureError(raisedAt(10, 10, 100, 2, 10), limit);
            EXPECT_DOUBLE_EQ(tail.mMean, 0.2);
            EXPECT_EQ(tail.mP99, 10.0);
        }
    }
}
