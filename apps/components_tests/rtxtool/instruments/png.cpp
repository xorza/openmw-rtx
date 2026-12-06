#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/pngtext.hpp>
#include <apps/rtxtool/instruments/png.hpp>
#include <apps/rtxtool/model/pictureshelf.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/result.hpp>
#include <components/testing/util.hpp>

namespace RtxTool
{
    namespace
    {
        /// A picture's samples as a value two of them compare by.
        std::vector<std::uint16_t> samplesOf(const PngImage& image)
        {
            return { image.getSamples().begin(), image.getSamples().end() };
        }

        /// The CRC the format specifies for the empty `IEND` chunk, published with it, so the test's
        /// own CRC is the specification's before it judges anybody else's.
        TEST(RtxPngTest, theChunkCrcIsTheOneThePngSpecificationPublishes)
        {
            EXPECT_EQ(Rtx::Testing::crcOf("IEND"), 0xAE426082u);
        }

        /// A picture written with a description carries it whole, UTF-8 and all, as the one text
        /// chunk of the file, under the keyword viewers show; and the pixels are the pixels a
        /// picture written without one has. Written without one, the file carries no text.
        TEST(RtxPngTest, aDescriptionTravelsInsideThePictureAndLeavesItsPixelsAlone)
        {
            constexpr std::array<std::uint8_t, 8> pixels{ 255, 0, 0, 255, 0, 128, 255, 64 };
            const std::string description = "# -2,-10 at -9491, -74261, 450 — bearing 265°\n[view]\npos = 1, 2, 3\n";

            const std::filesystem::path plain = TestingOpenMW::currentTestDirPath() / "plain.png";
            const std::filesystem::path described = TestingOpenMW::currentTestDirPath() / "described.png";
            ASSERT_TRUE(writePng(plain, 2, 1, pixels).isOk());
            ASSERT_TRUE(writePng(described, 2, 1, pixels, description).isOk());

            EXPECT_TRUE(Rtx::Testing::readPngTexts(plain).empty());

            const std::vector<Rtx::Testing::PngText> texts = Rtx::Testing::readPngTexts(described);
            ASSERT_EQ(texts.size(), 1u);
            EXPECT_EQ(texts[0].mKey, "Description");
            EXPECT_EQ(texts[0].mText, description);

            const Result<PngImage, std::string> read = readPng(described);
            ASSERT_TRUE(read.isOk()) << read.error();
            EXPECT_EQ(read.value().getWidth(), 2u);
            EXPECT_EQ(read.value().getHeight(), 1u);
            std::vector<std::uint16_t> widened;
            widened.reserve(pixels.size());
            for (const std::uint8_t level : pixels)
                widened.push_back(static_cast<std::uint16_t>(level * sSamplesPerLevel));
            EXPECT_EQ(samplesOf(read.value()), widened);

            // **A picture kept as it was written is the picture read back**, so a verb judges the
            // run's pictures off its shelf by the numbers it would have read from the files.
            PictureShelf shelf;
            EXPECT_EQ(shelf.find(plain), nullptr) << "a picture nobody kept";
            shelf.keep(plain, 2, 1, pixels);
            const PngImage* const kept = shelf.find(plain);
            ASSERT_NE(kept, nullptr);
            EXPECT_EQ(kept->getWidth(), 2u);
            EXPECT_EQ(kept->getHeight(), 1u);
            EXPECT_EQ(samplesOf(*kept), samplesOf(read.value()));

            // **A picture the disk refuses is an error, described or not**: a full disk refuses the bytes
            // at the write or at the close, and either way the run is told.
            const std::filesystem::path full("/dev/full");
            if (std::filesystem::exists(full))
            {
                EXPECT_FALSE(writePng(full, 2, 1, pixels).isOk()) << "a full disk took a picture";
                EXPECT_FALSE(writePng(full, 2, 1, pixels, description).isOk()) << "a full disk took a picture";
            }
        }

        /// **A picture holds four samples a pixel of its sides**, which every comparison indexes by: one built of
        /// another count is refused where it is built. A picture of no pixels is one.
        TEST(RtxPngTest, aPictureOfAnotherSizeThanItSaysIsRefusedWhereItIsBuilt)
        {
            EXPECT_TRUE(PngImage(0, 0, {}).getSamples().empty());
            EXPECT_EQ(PngImage(2, 1, std::vector<std::uint16_t>(8)).getSamples().size(), 8u);
            Rtx::Testing::expectAssertDies(
                [] { PngImage(2, 1, std::vector<std::uint16_t>(7)); }, "a picture of another size than it says");
        }

        /// **A sixteen-bit picture reads back sample for sample**, the ends of the scale, the middle
        /// and a sample beside a byte's level included, with its description, and is kept as it reads;
        /// and an eight-bit one reads on the same scale, a level `v` as `257 v`, which the test above
        /// holds.
        TEST(RtxPngTest, aSixteenBitPictureReadsBackSampleForSample)
        {
            constexpr std::array<std::uint16_t, 8> samples{ 0, 1, 32768, 65535, 257, 258, 25700, 25829 };

            const std::filesystem::path deep = TestingOpenMW::currentTestDirPath() / "deep.png";
            ASSERT_TRUE(writePng(deep, 2, 1, samples, "a mean").isOk());

            const Result<PngImage, std::string> read = readPng(deep);
            ASSERT_TRUE(read.isOk()) << read.error();
            EXPECT_EQ(read.value().getWidth(), 2u);
            EXPECT_EQ(read.value().getHeight(), 1u);
            EXPECT_EQ(samplesOf(read.value()), std::vector<std::uint16_t>(samples.begin(), samples.end()));

            PictureShelf shelf;
            shelf.keep(deep, 2, 1, samples);
            ASSERT_NE(shelf.find(deep), nullptr);
            EXPECT_EQ(samplesOf(*shelf.find(deep)), samplesOf(read.value()));

            const std::vector<Rtx::Testing::PngText> texts = Rtx::Testing::readPngTexts(deep);
            ASSERT_EQ(texts.size(), 1u);
            EXPECT_EQ(texts[0].mText, "a mean");

            // **Stored most significant byte first**, as PNG states it, which a round trip through
            // one plugin cannot see. Two pixels of four samples, a filter byte before the row. The
            // first pixel's bytes are its own under every filter, which predicts it from nought:
            // 0, 1, 32768 and 65535 are `00 00`, `00 01`, `80 00` and `FF FF`.
            const std::string rows = Rtx::Testing::readPngRows(deep, 1 + samples.size() * 2);
            EXPECT_EQ(rows.substr(1, 8), std::string("\x00\x00\x00\x01\x80\x00\xff\xff", 8));
        }

        /// What could not be written or read says which file and what was wrong with it, each of the
        /// three ways a read fails apart.
        TEST(RtxPngTest, aFailedWriteOrReadSaysWhichFileAndWhy)
        {
            constexpr std::array<std::uint8_t, 4> pixel{ 1, 2, 3, 255 };

            const std::filesystem::path nowhere = TestingOpenMW::currentTestDirPath() / "no-such-dir" / "picture.png";
            // The file's name, then the system's own words for why, which are each system's to spell.
            const std::string named = "could not write " + Files::pathToUnicodeString(nowhere) + ": ";
            for (const std::string& refused :
                { writePng(nowhere, 1, 1, pixel).error(), writePng(nowhere, 1, 1, pixel, "described").error() })
            {
                EXPECT_TRUE(refused.starts_with(named)) << refused;
                EXPECT_GT(refused.size(), named.size()) << "the reason is missing";
            }

            EXPECT_EQ(readPng(nowhere).error(), Files::pathToUnicodeString(nowhere) + " is missing");

            const std::filesystem::path text = TestingOpenMW::currentTestDirPath() / "text.png";
            std::ofstream(text) << "not a picture";
            EXPECT_EQ(readPng(text).error(), Files::pathToUnicodeString(text) + " does not decode");
        }
    }
}
