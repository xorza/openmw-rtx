#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <components/contentstore/store.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/passkit/contentbytes.hpp>
#include <components/rtx/preprocess/passkit/stampedrecords.hpp>
#include <components/testing/util.hpp>

namespace Rtx
{
    namespace
    {
        using Records = StampedRecords<std::uint16_t>;

        void putKey(Misc::ByteBuffer& into, const std::string_view key)
        {
            ContentBytes::putRun(into, std::span<const char>(key));
        }

        void putPayload(Misc::ByteBuffer& into, const std::uint16_t& payload)
        {
            ContentBytes::put(into, payload);
        }

        bool takeKey(std::span<const std::byte>& from, std::string& key)
        {
            std::vector<char> name;
            if (!ContentBytes::takeRun(from, name))
                return false;
            key.assign(name.begin(), name.end());
            return true;
        }

        bool takePayload(std::span<const std::byte>& from, std::uint16_t& payload)
        {
            return ContentBytes::take(from, payload);
        }

        std::optional<Records> decoded(const Misc::ByteBuffer& bytes)
        {
            std::span<const std::byte> from = bytes;
            std::optional<Records> read = Records::decode(from, takeKey, takePayload);
            if (read.has_value() && !from.empty())
                return std::nullopt;
            return read;
        }

        std::vector<std::uint64_t> stampsOf(const Records& records, const std::string_view key)
        {
            std::vector<std::uint64_t> stamps;
            for (const Records::Record& record : records.of(key))
                stamps.push_back(record.mStamp);
            return stamps;
        }

        /// **A key holds a record a stamp, the least recently named dropped past four, the earliest filed of those
        /// named one day**: five stamps named on days 100 to 104 keep the last four; a stamp filed again is one
        /// record, the last filed of its key; and of four named one day, the next filing drops the first filed, which
        /// is the stamp that was not filed again. A naming is a change once a day, and a record goes once no run
        /// named it for more than thirty days: on day 133 the one named on day 102, and on day 134 the one named on
        /// 103, thirty-one days before it.
        TEST(RtxStampedRecordsTest, aKeyHoldsARecordAStampToABoundAndAnAge)
        {
            static_assert(sRecordsPerKeyMost == 4);
            static_assert(sRecordUnnamedDaysMost == 30);
            Records records;
            EXPECT_FALSE(records.isChanged());
            for (std::uint32_t at = 0; at < 5; ++at)
                records.file("a", 10 + at, static_cast<std::uint16_t>(at), 100 + at);
            EXPECT_TRUE(records.isChanged());
            EXPECT_EQ(records.size(), 4u);
            EXPECT_EQ(stampsOf(records, "a"), (std::vector<std::uint64_t>{ 11, 12, 13, 14 }));
            EXPECT_TRUE(records.of("b").empty());

            records.file("a", 12, 7, 102);
            EXPECT_EQ(stampsOf(records, "a"), (std::vector<std::uint64_t>{ 11, 13, 14, 12 }));
            ASSERT_NE(records.name("a", 12, 102), nullptr);
            EXPECT_EQ(*records.name("a", 12, 102), 7u) << "the payload filed over the one it had";
            EXPECT_EQ(records.name("a", 15, 102), nullptr) << "a stamp it has no record of";
            EXPECT_EQ(records.name("b", 12, 102), nullptr) << "a key it has no record of";

            records.markWritten();
            EXPECT_NE(records.name("a", 11, 101), nullptr);
            EXPECT_FALSE(records.isChanged()) << "named on the day it was";
            EXPECT_NE(records.name("a", 11, 105), nullptr);
            EXPECT_TRUE(records.isChanged()) << "named on another day";

            Records sameDay;
            for (const std::uint64_t stamp : std::array<std::uint64_t, 4>{ 1, 2, 3, 4 })
                sameDay.file("k", stamp, 0, 50);
            sameDay.file("k", 1, 0, 50);
            sameDay.file("k", 5, 0, 50);
            EXPECT_EQ(stampsOf(sameDay, "k"), (std::vector<std::uint64_t>{ 3, 4, 1, 5 }))
                << "2, the earliest filed of four named one day";

            // Named now on days 105, 103, 104 and 102.
            records.markWritten();
            records.dropUnnamed(133);
            EXPECT_EQ(stampsOf(records, "a"), (std::vector<std::uint64_t>{ 11, 13, 14 })) << "102, 31 days before";
            EXPECT_TRUE(records.isChanged());
            records.markWritten();
            records.dropUnnamed(134);
            EXPECT_EQ(records.size(), 2u) << "103, 31 days before 134";
            records.dropUnnamed(134);
            EXPECT_EQ(records.size(), 2u);
            records.dropUnnamed(200);
            EXPECT_EQ(records.size(), 0u);
            EXPECT_EQ(records.begin(), records.end()) << "a key with no record left is no key";
        }

        /// **What is laid is read back as it was, and nothing that no filing leaves is read at all**: two keys, one
        /// of two records, come back record for record. A count of keys past what the bytes could hold, a key of no
        /// record, one of five, one with a stamp twice and a key that stands twice are each no records, as is a file
        /// cut short. One key of one record is four bytes of count, a name's four and its characters, a byte of
        /// records, then the stamp's eight, the day's four and the payload's two.
        TEST(RtxStampedRecordsTest, whatIsLaidIsReadBackAndNothingNoFilingLeaves)
        {
            Records records;
            records.file("a", 10, 1, 100);
            records.file("a", 11, 2, 101);
            records.file("b", 20, 3, 102);
            Misc::ByteBuffer bytes;
            records.encode(bytes, putKey, putPayload);

            const std::optional<Records> read = decoded(bytes);
            ASSERT_TRUE(read.has_value());
            EXPECT_FALSE(read->isChanged());
            EXPECT_EQ(read->size(), 3u);
            ASSERT_EQ(read->of("a").size(), 2u);
            EXPECT_EQ(read->of("a")[0].mStamp, 10u);
            EXPECT_EQ(read->of("a")[0].mDay, 100u);
            EXPECT_EQ(read->of("a")[0].mPayload, 1u);
            EXPECT_EQ(read->of("a")[1].mStamp, 11u);
            EXPECT_EQ(read->of("a")[1].mDay, 101u);
            EXPECT_EQ(read->of("a")[1].mPayload, 2u);
            ASSERT_EQ(read->of("b").size(), 1u);
            EXPECT_EQ(read->of("b")[0].mPayload, 3u);

            Misc::ByteBuffer cut = bytes;
            cut.pop_back();
            EXPECT_FALSE(decoded(cut).has_value()) << "cut short";

            Records one;
            one.file("k", 10, 1, 100);
            Misc::ByteBuffer single;
            one.encode(single, putKey, putPayload);
            constexpr std::size_t recordBytes = 8 + 4 + 2;
            ASSERT_EQ(single.size(), 4u + 4 + 1 + 1 + recordBytes);
            const auto with = [&](const std::size_t at, const std::uint8_t value) {
                Misc::ByteBuffer copy = single;
                copy[at] = std::byte{ value };
                return copy;
            };
            EXPECT_TRUE(decoded(single).has_value()) << "the file as laid";
            EXPECT_FALSE(decoded(with(3, 0xff)).has_value()) << "sixteen million keys in a file of two dozen bytes";
            EXPECT_FALSE(decoded(with(9, 0)).has_value()) << "a key of no record";

            // The one record four more times is a key of five, and once more with the count at two a stamp twice.
            const std::span<const std::byte> record = std::span<const std::byte>(single).last(recordBytes);
            Misc::ByteBuffer twice = with(9, 2);
            twice.insert(twice.end(), record.begin(), record.end());
            EXPECT_FALSE(decoded(twice).has_value()) << "a stamp twice under one key";
            twice[twice.size() - recordBytes] = std::byte{ 11 };
            EXPECT_TRUE(decoded(twice).has_value()) << "and two stamps";
            Misc::ByteBuffer five = with(9, 5);
            for (std::uint8_t at = 1; at < 5; ++at)
            {
                five.insert(five.end(), record.begin(), record.end());
                five[five.size() - recordBytes] = std::byte{ static_cast<std::uint8_t>(10 + at) };
            }
            EXPECT_FALSE(decoded(five).has_value()) << "five records under one key";

            // The key and its record once more, under a count of two keys.
            Misc::ByteBuffer repeated = with(0, 2);
            repeated.insert(repeated.end(), single.begin() + 4, single.end());
            EXPECT_FALSE(decoded(repeated).has_value()) << "a key that stands twice";
            repeated[4 + 4 + 1 + 1 + recordBytes + 4] = std::byte{ 'j' };
            EXPECT_TRUE(decoded(repeated).has_value()) << "and two keys";
        }

        /// **A file of records is its kind's, under the signature it was made under, whole, or it is none**: the body
        /// laid between a start and a seal comes back; another magic, format or signature, a byte of the body
        /// changed, which the digest finds, a file cut short and one shorter than a digest are each no file, as one
        /// that is not there is.
        TEST(RtxRecordFileTest, aFileIsItsKindsUnderItsSignatureWholeOrNone)
        {
            constexpr RecordFileKind kind{ .mMagic = 0x54534554, .mFormat = 3, .mName = "test" };
            Misc::ByteBuffer file;
            RecordFile::begin(file, kind, 77);
            ContentBytes::put(file, std::uint32_t{ 0xabcdef01 });
            RecordFile::seal(file, kind);
            ASSERT_EQ(file.size(), 4u + 4 + 8 + 4 + 16);

            const std::optional<std::span<const std::byte>> body = RecordFile::bodyOf(file, kind, 77);
            ASSERT_TRUE(body.has_value());
            ASSERT_EQ(body->size(), 4u);
            EXPECT_EQ(body->data(), file.data() + 16) << "the body where it stands in the file";

            EXPECT_FALSE(RecordFile::bodyOf(file, kind, 78).has_value()) << "another signature";
            for (const RecordFileKind& other : {
                     RecordFileKind{ .mMagic = kind.mMagic + 1, .mFormat = 3, .mName = "test" },
                     RecordFileKind{ .mMagic = kind.mMagic, .mFormat = 4, .mName = "test" },
                     RecordFileKind{ .mMagic = kind.mMagic, .mFormat = 3, .mName = "tess" },
                 })
                EXPECT_FALSE(RecordFile::bodyOf(file, other, 77).has_value()) << other.mMagic << ' ' << other.mFormat;
            Misc::ByteBuffer changed = file;
            changed[17] ^= std::byte{ 1 };
            EXPECT_FALSE(RecordFile::bodyOf(changed, kind, 77).has_value()) << "a byte of the body changed";
            const std::span<const std::byte> whole = file;
            EXPECT_FALSE(RecordFile::bodyOf(whole.first(whole.size() - 1), kind, 77).has_value()) << "cut short";
            EXPECT_FALSE(RecordFile::bodyOf(whole.first(15), kind, 77).has_value()) << "shorter than a digest";

            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "records";
            Misc::ByteBuffer bytes;
            EXPECT_FALSE(RecordFile::read(path, kind, 77, bytes).has_value()) << "no file";
            ASSERT_TRUE(
                Platform::writeWhole(path, std::span<const std::byte>(file), Platform::Durability::Whole).isOk());
            const std::optional<std::span<const std::byte>> read = RecordFile::read(path, kind, 77, bytes);
            ASSERT_TRUE(read.has_value());
            EXPECT_EQ(read->size(), 4u);
        }

        /// **A write is due once an interval, to one caller, the first an interval after the start**: of a session
        /// started at a second with ten between writes, asks at 1 and at 10.999 are refused, the one at 11 is the
        /// first's, the next at 11 and at 20.999 are refused again, and the one at 25 is due, the next after it at
        /// 35. What is handed stands beside the store's entries once its thread wrote it.
        TEST(RtxRecordWritesTest, aWriteIsDueOnceAnIntervalAndLandsBesideTheStore)
        {
            using Clock = std::chrono::steady_clock;
            using namespace std::chrono_literals;
            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            const Clock::time_point epoch{};
            RecordWrites writes(store, "kept.records", epoch + 1s, 10s);
            EXPECT_FALSE(writes.claim(epoch + 1s));
            EXPECT_FALSE(writes.claim(epoch + 10999ms));
            EXPECT_TRUE(writes.claim(epoch + 11s));
            EXPECT_FALSE(writes.claim(epoch + 11s));
            EXPECT_FALSE(writes.claim(epoch + 20999ms));
            EXPECT_TRUE(writes.claim(epoch + 25s));
            EXPECT_FALSE(writes.claim(epoch + 34999ms));
            EXPECT_TRUE(writes.claim(epoch + 35s));

            writes.hand(Misc::ByteBuffer{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } });
            store.flush();
            Misc::ByteBuffer read;
            ASSERT_TRUE(Platform::readWhole(store.getDirectory() / "kept.records", read, Platform::sUnbounded).isOk());
            EXPECT_EQ(read, (Misc::ByteBuffer{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } }));
        }
    }
}
