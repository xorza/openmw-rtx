#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <latch>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC formats, which Windows's gl.h lacks

#include <components/contentstore/key.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/platform/wholefile.hpp>
#include <components/resource/imageheader.hpp>
#include <components/rtx/image/imagefacts.hpp>
#include <components/rtx/image/specularlayout.hpp>
#include <components/rtx/preprocess/passkit/headerderived.hpp>
#include <components/rtx/preprocess/passkit/stampedrecords.hpp>
#include <components/rtx/preprocess/sourceindex.hpp>
#include <components/testing/util.hpp>

namespace Rtx
{
    namespace
    {
        /// A record of a DXT1 file of 8 by 8 in three levels, its facts told apart by `stamp`.
        SourceRecord recordOf(const std::uint64_t stamp)
        {
            return SourceRecord{ .mShape = Resource::HeaderShape{ .mWidth = 8,
                                     .mHeight = 8,
                                     .mDepth = 1,
                                     .mInternalFormat = GL_COMPRESSED_RGB_S3TC_DXT1_EXT,
                                     .mPixelFormat = GL_COMPRESSED_RGB_S3TC_DXT1_EXT,
                                     .mDataType = GL_UNSIGNED_BYTE,
                                     .mPacking = 1,
                                     .mRowLength = 0,
                                     .mOrigin = osg::Image::TOP_LEFT,
                                     .mMipmaps = { 32, 40 } },
                .mFacts = FileFacts{ .mFile = ContentStore::Key{ { stamp, stamp + 1 } },
                    .mFacts = ImageFacts{ .mReachesSolid = stamp % 2 == 0,
                        .mCutMisstates = static_cast<float>(stamp % 7) / 8.0f,
                        .mMean = MeanTexel{},
                        .mAlphaRange = AlphaRange{ .mLow = 3, .mHigh = static_cast<std::uint8_t>(stamp) },
                        .mSpecularLayout = SpecularLayout::Classic } } };
        }

        void expectSame(const std::optional<SourceRecord>& found, const SourceRecord& filed)
        {
            ASSERT_TRUE(found.has_value());
            EXPECT_EQ(found->mShape, filed.mShape);
            EXPECT_EQ(found->mFacts.mFile, filed.mFacts.mFile);
            EXPECT_EQ(found->mFacts.mFacts.mReachesSolid, filed.mFacts.mFacts.mReachesSolid);
            EXPECT_EQ(found->mFacts.mFacts.mCutMisstates, filed.mFacts.mFacts.mCutMisstates);
            EXPECT_EQ(found->mFacts.mFacts.mAlphaRange, filed.mFacts.mFacts.mAlphaRange);
            EXPECT_EQ(found->mFacts.mFacts.mSpecularLayout, filed.mFacts.mFacts.mSpecularLayout);
        }

        void write(const std::filesystem::path& path, const std::span<const std::byte> bytes)
        {
            ASSERT_TRUE(Platform::writeWhole(path, bytes, Platform::Durability::Whole).isOk());
        }

        /// **What is filed is found by the next session at its path and stamp, as it was filed**: one path at two
        /// stamps and another at one, laid and written, then read by another index on the same file: each record
        /// comes back whole, a stamp none was filed at finds nothing, and so does a path none was. Nothing moved
        /// since the read; a find on another day marks the record named, which is a change, until it is laid again.
        TEST(RtxSourceIndexTest, whatIsFiledIsFoundByTheNextSessionAtItsPathAndStamp)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "sources.index";
            {
                SourceIndex index(path);
                EXPECT_EQ(index.size(), 0u);
                index.file("textures/a.dds", 10, recordOf(10), 100);
                index.file("textures/a.dds", 11, recordOf(11), 100);
                index.file("textures/b.dds", 20, recordOf(20), 100);
                expectSame(index.find("textures/a.dds", 10, 100), recordOf(10));
                EXPECT_TRUE(index.isChanged());
                write(path, index.serialise());
                EXPECT_FALSE(index.isChanged());
            }

            SourceIndex next(path);
            EXPECT_EQ(next.size(), 3u);
            expectSame(next.find("textures/a.dds", 10, 100), recordOf(10));
            expectSame(next.find("textures/a.dds", 11, 100), recordOf(11));
            expectSame(next.find("textures/b.dds", 20, 100), recordOf(20));
            EXPECT_FALSE(next.find("textures/a.dds", 12, 100).has_value()) << "another stamp";
            EXPECT_FALSE(next.find("textures/c.dds", 10, 100).has_value()) << "another path";
            EXPECT_FALSE(next.isChanged()) << "a find on the day the record was named";
            EXPECT_TRUE(next.find("textures/b.dds", 20, 101).has_value());
            EXPECT_TRUE(next.isChanged()) << "a record named on another day";
            EXPECT_EQ(next.serialise().size(), std::filesystem::file_size(path)) << "the same records, laid alike";
            EXPECT_FALSE(next.isChanged());

            next.dropUnnamed(131);
            EXPECT_EQ(next.size(), 1u) << "the two named on day 100, 31 days before; the one named on 101 stays";
        }

        /// **Every loader's thread asks and files at once**: two threads file 200 records each, the odd stamps and the
        /// even, and find each as they filed it, while the index is laid beside them. All 400 stand after, whole.
        TEST(RtxSourceIndexTest, twoThreadsFileAndFindAtOnce)
        {
            SourceIndex index(TestingOpenMW::currentTestDirPath() / "sources.index");
            constexpr std::uint64_t each = 200;
            std::latch both(2);
            std::array<std::uint64_t, 2> found{};
            {
                std::array<std::jthread, 2> threads;
                for (std::uint64_t at = 0; at < 2; ++at)
                    threads[at] = std::jthread([&, at] {
                        both.arrive_and_wait();
                        for (std::uint64_t record = 0; record < each; ++record)
                        {
                            const std::uint64_t stamp = 2 * record + at;
                            const std::string path = "textures/" + std::to_string(stamp) + ".dds";
                            index.file(path, stamp, recordOf(stamp), 100);
                            const std::optional<SourceRecord> back = index.find(path, stamp, 100);
                            found[at] += back.has_value() && back->mFacts.mFile == recordOf(stamp).mFacts.mFile;
                            if (record % 50 == 0)
                                std::ignore = index.serialise();
                        }
                    });
            }
            EXPECT_EQ(found, (std::array<std::uint64_t, 2>{ each, each }));
            EXPECT_EQ(index.size(), 2 * each);
            for (std::uint64_t stamp = 0; stamp < 2 * each; ++stamp)
                expectSame(index.find("textures/" + std::to_string(stamp) + ".dds", stamp, 100), recordOf(stamp));
        }

        /// **A file's stamp stands for it once the file was last written two seconds before it was stamped**, the
        /// coarsest tick of a file system's clock: written two seconds before, it is settled; a tick less than two
        /// seconds before, at the stamping itself, or after it, as on a share whose clock runs ahead, it is not.
        TEST(RtxSourceIndexTest, aFileIsSettledOnceItsLastWriteIsATickOfAnyClockBehindItsStamp)
        {
            using namespace std::chrono_literals;
            static_assert(SourceIndex::sSettledAfter == 2s);
            const std::filesystem::file_time_type stamped{ 1000s };
            EXPECT_TRUE(SourceIndex::isSettled(stamped - 2s, stamped));
            EXPECT_TRUE(SourceIndex::isSettled(stamped - 24h, stamped));
            EXPECT_FALSE(
                SourceIndex::isSettled(stamped - 2s + std::filesystem::file_time_type::duration{ 1 }, stamped));
            EXPECT_FALSE(SourceIndex::isSettled(stamped, stamped));
            EXPECT_FALSE(SourceIndex::isSettled(stamped + 1h, stamped));
        }

        /// **An index that does not read whole, or holds a shape no image has, is an empty one**: a byte of its body
        /// changed, which its digest finds, and the file cut short each read as no record. And a file whose digest
        /// holds is still held to its records: one record laid by the index's own layout, sealed again with a width
        /// of nought, a packing of three, an offset that does not rise, or three levels' offsets under sides of two
        /// texels, which halve to two levels, reads as no record; sealed again as it was laid, it reads as one.
        TEST(RtxSourceIndexTest, anIndexThatDoesNotReadWholeOrHoldsNoImagesShapeIsEmpty)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "sources.index";
            Misc::ByteBuffer bytes;
            {
                SourceIndex index(path);
                index.file("textures/a.dds", 10, recordOf(10), 100);
                bytes = index.serialise();
            }
            const auto sizeOf = [&](const Misc::ByteBuffer& file) {
                write(path, file);
                return SourceIndex(path).size();
            };
            ASSERT_EQ(sizeOf(bytes), 1u) << "the file as laid";

            Misc::ByteBuffer changed = bytes;
            changed[20] ^= std::byte{ 1 };
            EXPECT_EQ(sizeOf(changed), 0u) << "a byte changed";
            Misc::ByteBuffer cut = bytes;
            cut.pop_back();
            EXPECT_EQ(sizeOf(cut), 0u) << "cut short";

            // The magic, the format and the signature; a count of paths; the path, a count and its fourteen
            // characters; a count of records; the stamp and the day; then the shape: its width first, its packing
            // after six values of four bytes, and the two offsets a byte and nine values of four after the width.
            constexpr RecordFileKind kind{ .mMagic = 0x53585452, .mFormat = 2, .mName = "sources" };
            constexpr std::size_t widthAt = 16 + 4 + 4 + 14 + 1 + 8 + 4;
            constexpr std::size_t packingAt = widthAt + 6 * 4;
            constexpr std::size_t offsetsAt = widthAt + 8 * 4 + 1 + 4;
            const auto sealedWith = [&](const std::size_t at, const std::uint8_t value) {
                Misc::ByteBuffer file(bytes.begin(), bytes.end() - 16);
                file[at] = std::byte{ value };
                RecordFile::seal(file, kind);
                return file;
            };
            ASSERT_EQ(bytes[widthAt], std::byte{ 8 }) << "the layout this test reads is the one laid";
            ASSERT_EQ(bytes[packingAt], std::byte{ 1 }) << "the layout this test reads is the one laid";
            ASSERT_EQ(bytes[offsetsAt], std::byte{ 32 }) << "the layout this test reads is the one laid";
            ASSERT_EQ(bytes[offsetsAt + 4], std::byte{ 40 }) << "the layout this test reads is the one laid";
            EXPECT_EQ(sizeOf(sealedWith(widthAt, 8)), 1u) << "sealed again as it was laid";
            EXPECT_EQ(sizeOf(sealedWith(widthAt, 0)), 0u) << "a width of nought";
            EXPECT_EQ(sizeOf(sealedWith(packingAt, 3)), 0u) << "a packing no image has";
            EXPECT_EQ(sizeOf(sealedWith(offsetsAt + 4, 32)), 0u) << "an offset that does not rise";
            EXPECT_EQ(sizeOf(sealedWith(offsetsAt, 0)), 0u) << "a second level where the first stands";

            // Sides of two texels halve to two levels, one offset: the record's two are a level too many. Its height
            // stands four bytes after its width.
            Misc::ByteBuffer small(bytes.begin(), bytes.end() - 16);
            small[widthAt] = std::byte{ 2 };
            small[widthAt + 4] = std::byte{ 2 };
            RecordFile::seal(small, kind);
            EXPECT_EQ(sizeOf(small), 0u) << "more levels than its sides halve to";
        }
    }
}
