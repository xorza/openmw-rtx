#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <sys/stat.h>
#include <unistd.h>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/testing/util.hpp>

namespace ContentStore
{
    namespace
    {
        constexpr std::array<std::uint32_t, 1> sVersions{ 1 };
        constexpr Policy sPolicy{ .mVersions = sVersions };
        constexpr Key sKey{ { 0x0123456789abcdefull, 0xfedcba9876543210ull } };

        /// An entry's tail: its one segment's record, 24 bytes whose first eight are the segment's end, and its
        /// trailer, 64 bytes whose table's digest stands at 32 and whose payload's length at 48.
        constexpr std::size_t sRecordBytes = 24;
        constexpr std::size_t sTailBytes = sRecordBytes + 64;
        constexpr std::size_t sTableDigestAt = sRecordBytes + 32;
        constexpr std::size_t sLengthAt = sRecordBytes + 48;

        /// One entry of 5000 bytes, written and on the disk.
        std::filesystem::path writeEntry(const std::filesystem::path& folder)
        {
            Store store(folder, sPolicy);
            store.write(Filed{
                .mKey = sKey, .mKind = 0, .mVersion = 1, .mPayload = Misc::ByteBuffer(5000), .mSegmentEnds = {} });
            store.flush();
            return store.pathOf(sKey, 0);
        }

        /// **A payload is bounded on the ranged read's path as on the whole one's**: a file whose trailer and length
        /// agree on a payload a byte past the most one holds is refused on its size and deleted, where the ranged
        /// read took a buffer by what the trailer said. Sparse, so the gigabyte is no gigabyte written.
        TEST(ContentStoreLinuxTest, anEntryPastTheMostAPayloadHoldsIsRefusedOnTheRangedRead)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const std::filesystem::path path = writeEntry(folder);

            std::array<char, sTailBytes> tail{};
            {
                std::ifstream file(path, std::ios::binary);
                file.seekg(5000);
                file.read(tail.data(), tail.size());
                ASSERT_TRUE(file.good());
            }
            // Its one segment ends where the payload does, and its table's digest holds: a file every other check
            // passes.
            const std::uint64_t past = Store::sPayloadMost + 1;
            std::memcpy(tail.data(), &past, sizeof(past));
            std::memcpy(tail.data() + sLengthAt, &past, sizeof(past));
            Misc::HashState table;
            table.add(std::as_bytes(std::span(tail).first(sRecordBytes)));
            const Misc::DigestWords digest = table.getWords();
            std::memcpy(tail.data() + sTableDigestAt, digest.data(), sizeof(digest));
            {
                std::ofstream file(path, std::ios::binary | std::ios::trunc);
                file.seekp(static_cast<std::streamoff>(past));
                file.write(tail.data(), tail.size());
            }
            ASSERT_EQ(std::filesystem::file_size(path), past + sTailBytes);

            Store store(folder, sPolicy);
            EXPECT_FALSE(store.open(sKey, 0, 1).has_value());
            EXPECT_FALSE(std::filesystem::exists(path));
            EXPECT_EQ(store.getStats().mRefused, 1u);
        }

        /// **A file the system will not open is a miss, and stays**: the fault is no fault of the entry's, which a
        /// refusal would delete for a play to compute again. The log says which file, as it does of one that would not
        /// read, and nothing of an entry that is not there.
        TEST(ContentStoreLinuxTest, anEntryTheSystemWillNotOpenIsAMissAndStays)
        {
            if (geteuid() == 0)
                GTEST_SKIP() << "the superuser opens a file of no permissions";

            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const std::filesystem::path path = writeEntry(folder);
            std::filesystem::permissions(path, std::filesystem::perms::none);

            Store store(folder, sPolicy);
            testing::internal::CaptureStdout();
            EXPECT_FALSE(store.open(Key{ { 1, 1 } }, 0, 1).has_value());
            EXPECT_EQ(testing::internal::GetCapturedStdout(), "") << "an entry that is not there is a miss as any is";
            testing::internal::CaptureStdout();
            EXPECT_FALSE(store.open(sKey, 0, 1).has_value());
            const std::string said = testing::internal::GetCapturedStdout();
            EXPECT_NE(said.find(Files::pathToUnicodeString(path.filename())), std::string::npos) << said;
            EXPECT_TRUE(std::filesystem::exists(path));
            EXPECT_EQ(store.getStats().mRefused, 0u);
            EXPECT_EQ(store.getStats().mMissed, 2u);

            std::filesystem::permissions(path, std::filesystem::perms::owner_all);
            EXPECT_TRUE(store.open(sKey, 0, 1).has_value()) << "the entry stands for the next ask";
        }

        /// **A folder the system will not let go is looked for again by the next start**: an entry of version 1 and
        /// a store that states 2 and keeps one build, whose start cannot move the version's folder out of a kind's
        /// folder it may not write. The folder stands, nothing is deleted, and the marker stays as the first build
        /// wrote it, so the next start of the same build, the kind's folder writable again, retires it, where a
        /// marker written at the first had it met.
        TEST(ContentStoreLinuxTest, aFolderThatWillNotBeRetiredIsLookedForAgainByTheNextStart)
        {
            if (geteuid() == 0)
                GTEST_SKIP() << "the superuser writes a folder of no permissions";

            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const std::filesystem::path path = writeEntry(folder);
            const std::filesystem::path kind = folder / "v4" / "0";
            constexpr std::array<std::uint32_t, 1> sNext{ 2 };
            const Policy stated{ .mVersions = sNext, .mGenerationsKept = 1 };
            const std::filesystem::path marker = folder / "v4" / "versions";
            const auto markerBytes = [&] {
                std::ifstream file(marker, std::ios::binary);
                return std::vector<char>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            };
            const std::vector<char> first = markerBytes();
            ASSERT_EQ(first.size(), 16u) << "the first build's one table of one kind";

            std::filesystem::permissions(kind, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
            {
                Store held(folder, stated);
                held.flushRetired();
                EXPECT_TRUE(std::filesystem::exists(path));
                EXPECT_EQ(held.getStats().mOutdated, 0u);
                EXPECT_EQ(markerBytes(), first);
            }

            std::filesystem::permissions(kind, std::filesystem::perms::owner_all);
            Store store(folder, stated);
            store.flushRetired();
            EXPECT_FALSE(std::filesystem::exists(path));
            EXPECT_EQ(store.getStats().mOutdated, 1u);
            EXPECT_NE(markerBytes(), first);
        }

        /// **One file of a name waits at the most**: the store's thread is held at its start, on a marker that is a
        /// pipe nothing has opened to write, while four files are handed, three of one name. Let go, it writes two:
        /// the last of the three and the one of the other name, the two before passed over unwritten.
        TEST(ContentStoreLinuxTest, aLaterFileOfANameTakesThePlaceOfOneStillWaiting)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const std::filesystem::path marker = folder / "v4" / "versions";
            std::filesystem::create_directories(marker.parent_path());
            ASSERT_EQ(mkfifo(marker.c_str(), 0600), 0);
            Store store(folder, sPolicy);
            store.writeBeside("kept.records", Misc::ByteBuffer{ std::byte{ 1 } });
            store.writeBeside("other.records", Misc::ByteBuffer{ std::byte{ 2 } });
            store.writeBeside("kept.records", Misc::ByteBuffer{ std::byte{ 3 } });
            store.writeBeside("kept.records", Misc::ByteBuffer{ std::byte{ 4 } });

            // Opened to write, which waits for the store's thread to have it open to read, and closed with nothing
            // written: the marker reads as none.
            ASSERT_TRUE(std::ofstream(marker).is_open());
            store.flush();

            const auto byteOf = [&](const char* const name) {
                std::ifstream file(store.getDirectory() / name, std::ios::binary);
                return file.get();
            };
            EXPECT_EQ(store.getStats().mSuperseded, 2u);
            EXPECT_EQ(store.getStats().mWritten, 2u);
            EXPECT_EQ(byteOf("kept.records"), 4);
            EXPECT_EQ(byteOf("other.records"), 2);
        }
    }
}
