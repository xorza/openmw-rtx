#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <ios>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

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
        /// An owner's three kinds: two facts, and a shape held in memory at any size, as the ray tracer's
        /// store holds its shapes.
        constexpr std::uint32_t sFact = 0;
        constexpr std::uint32_t sMean = 1;
        constexpr std::uint32_t sShape = 2;

        constexpr Policy sPolicy{ .mKindCount = 3 };

        /// A queue of 1 KiB, which two entries of more than half of it pass, where the owner's tens of megabytes
        /// would have a test build hundreds of megabytes of payload to reach its bound.
        constexpr Policy sSmallQueue{ .mKindCount = 3, .mQueuedBytesMost = 1024 };

        constexpr Key sKey{ { 0x0123456789abcdefull, 0xfedcba9876543210ull } };
        constexpr Key sOther{ { 0x1111111111111111ull, 0x2222222222222222ull } };
        constexpr Key sThird{ { 0x3333333333333333ull, 0x4444444444444444ull } };

        /// The bytes an entry of one segment holds past its payload: the segment's record, its end and its digest,
        /// 8 + 16, and the trailer, four words, two keys' worth, a length and two words more, 4 × 4 + 16 + 16 + 8 + 2
        /// × 4.
        constexpr std::size_t sRecordBytes = 24;
        constexpr std::size_t sTrailerBytes = 64;
        constexpr std::size_t sTailBytes = sRecordBytes + sTrailerBytes;

        /// Where a large entry's trailer starts, past its payload and its one record.
        constexpr std::size_t sTrailerAt = 5000 + sRecordBytes;

        constexpr std::size_t sLarge = 5000;

        Misc::ByteBuffer payloadOf(std::size_t bytes, std::uint32_t seed)
        {
            Misc::ByteBuffer payload(bytes);
            for (std::size_t at = 0; at < bytes; ++at)
                payload[at] = static_cast<std::byte>((at * 31 + seed) & 0xffu);
            return payload;
        }

        std::vector<char> readAll(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return std::vector<char>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }

        void writeAll(const std::filesystem::path& path, const std::vector<char>& bytes)
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }

        /// Every file under `folder`, at any depth, whose name ends with `suffix`.
        std::size_t countFiles(const std::filesystem::path& folder, const std::string& suffix)
        {
            std::size_t count = 0;
            for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(folder))
                if (entry.is_regular_file() && Files::pathToUnicodeString(entry.path().filename()).ends_with(suffix))
                    ++count;
            return count;
        }

        /// How many retired folders stand in the temporaries of the store at `folder`.
        std::size_t countRetired(const std::filesystem::path& folder)
        {
            std::size_t count = 0;
            for (const std::filesystem::directory_entry& entry :
                std::filesystem::directory_iterator(folder / "v4" / "tmp"))
                if (Files::pathToUnicodeString(entry.path().filename()).ends_with(".retired"))
                    ++count;
            return count;
        }

        /// One entry written and read back: the file stands where the key names it, as long as its payload, its one
        /// segment's record and its trailer, 5000 + 24 + 64 = 5088 bytes, in the folder of the key's first byte, `01`,
        /// in the folder of its version, `3`, in the folder of its kind, `0`, in the folder of the format, `v4`, and
        /// another store on the same folder reads it whole. Asked at another version it is another folder's, a miss
        /// that refuses nothing.
        TEST(ContentStoreTest, anEntryWrittenIsReadBackWholeByAnotherStoreOnTheSameFolder)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            const Misc::ByteBuffer payload = payloadOf(sLarge, 7);
            {
                Store store(folder, sPolicy);
                store.write(
                    Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payload, .mSegmentEnds = {} });
                store.flush();
                EXPECT_EQ(store.getStats().mWritten, 1u);
                EXPECT_EQ(store.pathOf(sKey, sFact, 3),
                    folder / "v4" / "0" / "3" / "01" / "0123456789abcdeffedcba9876543210");
                EXPECT_EQ(Store::sFormat, 4u);
            }
            EXPECT_EQ(std::filesystem::file_size(folder / "v4" / "0" / "3" / "01" / "0123456789abcdeffedcba9876543210"),
                sTailBytes + sLarge);
            EXPECT_EQ(countFiles(folder, ".partial"), 0u) << "the temporary was renamed into place";

            // **A flush with a patience answers what is left, and nought once nothing is**: the wait a start makes
            // under its loading screen, a few milliseconds at a time, ends with every write done as `flush` ends.
            {
                const std::filesystem::path apart = TestingOpenMW::currentTestDirPath() / "store-waited";
                std::filesystem::remove_all(apart);
                Store waited(apart, sPolicy);
                waited.write(
                    Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payload, .mSegmentEnds = {} });
                std::size_t asks = 0;
                while (waited.flushFor(std::chrono::milliseconds(1)) > 0)
                    ASSERT_LT(++asks, 60000u) << "the store never finished one write";
                EXPECT_EQ(waited.getStats().mWritten, 1u);
                EXPECT_EQ(waited.flushFor(std::chrono::milliseconds::zero()), 0u);
            }

            Store again(folder, sPolicy);
            again.flush();
            Misc::ByteBuffer read;
            ASSERT_TRUE(again.read(sKey, sFact, 3, read));
            EXPECT_EQ(read, payload);
            EXPECT_FALSE(again.read(sOther, sFact, 3, read)) << "no file";
            EXPECT_FALSE(again.read(sKey, sFact, 4, read)) << "another version's folder";
            EXPECT_FALSE(again.holds(sKey, sFact, 4));
            EXPECT_FALSE(again.open(sKey, sFact, 4).has_value());
            EXPECT_TRUE(again.holds(sKey, sFact, 3));

            const Stats stats = again.getStats();
            EXPECT_EQ(stats.mFound, 1u);
            EXPECT_EQ(stats.mReadBytes, payload.size()) << "the one entry read whole";
            EXPECT_EQ(stats.mMissed, 3u);
            EXPECT_EQ(stats.mRefused, 0u);
        }

        /// **Every file is untrusted**: a file shorter than its trailer, one whose magic, format, key,
        /// kind, length or digest is not what it should be, and one that names another version than the
        /// folder it stands in, are each a miss, and the file is gone after. **`holds` is one `stat`**, which opens
        /// nothing and refuses nothing: a file as long as a trailer is held, whatever a fault did to it,
        /// and the read that reaches it finds the fault.
        TEST(ContentStoreTest, aFileThatDoesNotMatchIsAMissAndIsDeleted)
        {
            struct Fault
            {
                const char* mName;
                std::function<void(std::vector<char>&)> mSpoil;
            };
            const std::vector<Fault> faults{
                { "shorter than its trailer", [](std::vector<char>& bytes) { bytes.resize(30); } },
                { "its magic", [](std::vector<char>& bytes) { bytes[sTrailerAt + 0] ^= 1; } },
                { "its format", [](std::vector<char>& bytes) { bytes[sTrailerAt + 4] ^= 1; } },
                { "a kind past the last", [](std::vector<char>& bytes) { bytes[sTrailerAt + 8] = 99; } },
                { "another key", [](std::vector<char>& bytes) { bytes[sTrailerAt + 16] ^= 1; } },
                { "another table's digest", [](std::vector<char>& bytes) { bytes[sTrailerAt + 32] ^= 1; } },
                { "another segment's digest", [](std::vector<char>& bytes) { bytes[sLarge + 8] ^= 1; } },
                { "no segment", [](std::vector<char>& bytes) { bytes[sTrailerAt + 56] = 0; } },
                { "more segments than a file holds", [](std::vector<char>& bytes) { bytes[sTrailerAt + 56] = 65; } },
                { "its payload", [](std::vector<char>& bytes) { bytes[100] ^= 1; } },
                { "a length past the file", [](std::vector<char>& bytes) { bytes[sTrailerAt + 48] += 1; } },
                { "a length short of the file", [](std::vector<char>& bytes) { bytes.push_back(0); } },
                { "another version than its folder's", [](std::vector<char>& bytes) { bytes[sTrailerAt + 12] ^= 1; } },
            };

            for (const Fault& fault : faults)
            {
                const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / fault.mName;
                {
                    Store store(folder, sPolicy);
                    store.write(Filed{ .mKey = sKey,
                        .mKind = sFact,
                        .mVersion = 3,
                        .mPayload = payloadOf(sLarge, 1),
                        .mSegmentEnds = {} });
                }

                Store again(folder, sPolicy);
                again.flush();
                const std::filesystem::path path = again.pathOf(sKey, sFact, 3);
                std::vector<char> bytes = readAll(path);
                fault.mSpoil(bytes);
                writeAll(path, bytes);

                const bool held = bytes.size() >= 64;
                EXPECT_EQ(again.holds(sKey, sFact, 3), held) << fault.mName;
                EXPECT_TRUE(std::filesystem::exists(path)) << fault.mName << ": a `stat` refused a file";
                EXPECT_EQ(again.getStats().mHeld, held ? 1u : 0u) << fault.mName;
                EXPECT_EQ(again.getStats().mUnheld, held ? 0u : 1u) << fault.mName;
                EXPECT_FALSE(again.holds(sOther, sFact, 3)) << "an entry never written";

                Misc::ByteBuffer read;
                EXPECT_FALSE(again.read(sKey, sFact, 3, read)) << fault.mName;
                EXPECT_FALSE(std::filesystem::exists(path)) << fault.mName;
                EXPECT_EQ(again.getStats().mRefused, 1u) << fault.mName;
            }
        }

        /// **The sweep removes stale temporaries and no entry**: the store has no cap, so three entries
        /// last used three, two and one hours ago all stay. A temporary file two days old is one a killed
        /// process left and goes; one written now is a live write and stays. **Every temporary stands in
        /// one folder**, the only one of the store's own a start lists.
        TEST(ContentStoreTest, theSweepRemovesStaleTemporariesAndNoEntry)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const auto now = std::filesystem::file_time_type::clock::now();
            std::filesystem::path oldest;
            std::filesystem::path middle;
            std::filesystem::path newest;
            {
                Store store(folder, sPolicy);
                store.write(Filed{ .mKey = sKey,
                    .mKind = sFact,
                    .mVersion = 3,
                    .mPayload = payloadOf(sLarge, 1),
                    .mSegmentEnds = {} });
                store.write(Filed{ .mKey = sOther,
                    .mKind = sFact,
                    .mVersion = 3,
                    .mPayload = payloadOf(sLarge, 2),
                    .mSegmentEnds = {} });
                store.write(Filed{ .mKey = sThird,
                    .mKind = sFact,
                    .mVersion = 3,
                    .mPayload = payloadOf(sLarge, 3),
                    .mSegmentEnds = {} });
                store.flush();
                oldest = store.pathOf(sKey, sFact, 3);
                middle = store.pathOf(sOther, sFact, 3);
                newest = store.pathOf(sThird, sFact, 3);
            }
            std::filesystem::last_write_time(oldest, now - std::chrono::hours(3));
            std::filesystem::last_write_time(middle, now - std::chrono::hours(2));
            std::filesystem::last_write_time(newest, now - std::chrono::hours(1));

            const std::filesystem::path stale = folder / "v4" / "tmp" / "0123456789abcdeffedcba9876543210.9-1.partial";
            const std::filesystem::path live = folder / "v4" / "tmp" / "0123456789abcdeffedcba9876543210.9-2.partial";
            writeAll(stale, { 'x' });
            writeAll(live, { 'x' });
            std::filesystem::last_write_time(stale, now - std::chrono::hours(48));

            Store swept(folder, sPolicy);
            swept.flushRetired();
            EXPECT_TRUE(std::filesystem::exists(oldest));
            EXPECT_TRUE(std::filesystem::exists(middle));
            EXPECT_TRUE(std::filesystem::exists(newest));
            EXPECT_FALSE(std::filesystem::exists(stale));
            EXPECT_TRUE(std::filesystem::exists(live));
            EXPECT_EQ(swept.getStats().mStale, 1u);
            EXPECT_EQ(swept.getStats().mOutdated, 0u);
        }

        /// **The folder of a version none of the last two builds makes is retired, once as a build the store has not
        /// met starts, and no entry is opened for it**: a fact of version 3, a mean of version 1 and a small fact of
        /// version 3, each written by a store that states no versions, and beside the mean a file of three bytes no
        /// trailer could be read from. A store stating 3, 2 and 2 has the mean's folder out of its place by the time
        /// its start is done, and deleted behind it, the mean and the three bytes both; one stating the same again,
        /// after the mean is written once more, lists nothing and keeps it. A second build, stating 4, keeps the
        /// first's facts beside its own and retires the mean's folder, which neither makes; the two started in turn
        /// retire nothing, as an A/B of two trees does. A third build, stating 5, takes the place of the one started
        /// longest ago, and the facts of version 3 go. **Kept one build deep**, each switch retires the other's.
        TEST(ContentStoreTest, theFolderOfAVersionItsOwnerMakesNoMoreIsRetiredOnceTheVersionsChange)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const auto writeOne
                = [&](const Key& key, const std::uint32_t kind, const std::uint32_t version, const std::size_t bytes) {
                      Store store(folder, sPolicy);
                      store.write(Filed{ .mKey = key,
                          .mKind = kind,
                          .mVersion = version,
                          .mPayload = payloadOf(bytes, 1),
                          .mSegmentEnds = {} });
                      store.flush();
                      return store.pathOf(key, kind, version);
                  };
            const std::filesystem::path fact = writeOne(sKey, sFact, 3, sLarge);
            const std::filesystem::path mean = writeOne(sOther, sMean, 1, sLarge);
            const std::filesystem::path small = writeOne(sThird, sFact, 3, 16);
            EXPECT_EQ(mean, folder / "v4" / "1" / "1" / "11" / "11111111111111112222222222222222");
            writeAll(mean.parent_path() / "33333333333333334444444444444444", { 'x', 'y', 'z' });

            // No version's folder: a name that is no number as the store writes one, and a file under one.
            const std::filesystem::path means = folder / "v4" / "1";
            for (const char* const name : { "x", "01", "1x" })
                std::filesystem::create_directories(means / name);
            writeAll(means / "9", { 'x' });

            constexpr std::array<std::uint32_t, 3> sNow{ 3, 2, 2 };
            {
                Store swept(folder, Policy{ .mKindCount = 3, .mVersions = sNow });
                swept.flush();
                EXPECT_FALSE(std::filesystem::exists(folder / "v4" / "1" / "1")) << "retired by the start itself";
                EXPECT_TRUE(std::filesystem::exists(fact));
                EXPECT_TRUE(std::filesystem::exists(small));
                Misc::ByteBuffer read;
                EXPECT_TRUE(swept.read(sThird, sFact, 3, read)) << "an entry kept reads";

                swept.flushRetired();
                EXPECT_EQ(swept.getStats().mOutdated, 2u) << "the mean, and three bytes no trailer was read from";
                EXPECT_EQ(countRetired(folder), 0u);
                for (const char* const name : { "x", "01", "1x", "9" })
                    EXPECT_TRUE(std::filesystem::exists(means / name)) << name;
            }

            EXPECT_EQ(writeOne(sOther, sMean, 1, sLarge), mean);
            {
                Store again(folder, Policy{ .mKindCount = 3, .mVersions = sNow });
                again.flushRetired();
                EXPECT_EQ(again.getStats().mOutdated, 0u) << "the versions retired already";
                EXPECT_TRUE(std::filesystem::exists(mean));
            }

            constexpr std::array<std::uint32_t, 3> sNext{ 4, 2, 2 };
            constexpr std::array<std::uint32_t, 3> sLater{ 5, 2, 2 };
            const auto outdatedAt = [&](const std::span<const std::uint32_t> versions, const std::uint32_t kept = 2) {
                Store started(folder, Policy{ .mKindCount = 3, .mVersions = versions, .mGenerationsKept = kept });
                started.flushRetired();
                return started.getStats().mOutdated;
            };
            EXPECT_EQ(outdatedAt(sNext), 1u) << "the mean alone, of a version neither build makes";
            EXPECT_TRUE(std::filesystem::exists(fact)) << "the build before's entry retired by the next";
            EXPECT_FALSE(std::filesystem::exists(mean));
            EXPECT_TRUE(std::filesystem::exists(small));

            EXPECT_EQ(outdatedAt(sNow), 0u) << "two builds started in turn";
            EXPECT_EQ(outdatedAt(sNext), 0u);
            EXPECT_TRUE(std::filesystem::exists(fact));

            EXPECT_EQ(outdatedAt(sLater), 2u) << "the facts of the build started longest ago";
            EXPECT_FALSE(std::filesystem::exists(fact));
            EXPECT_FALSE(std::filesystem::exists(small));

            const std::filesystem::path again = writeOne(sKey, sFact, 5, sLarge);
            EXPECT_EQ(outdatedAt(sNext, 1), 1u) << "kept one build deep, the build before's goes";
            EXPECT_FALSE(std::filesystem::exists(again));
            EXPECT_EQ(countRetired(folder), 0u);
        }

        /// **An older format's folder is retired by a start, a newer one's is left, and what a killed process left
        /// retired is deleted by the next start**: beside the store's own folder stand `v3`, holding an entry in
        /// its kind's shard and its marker, and `v5`, holding one file; in the temporaries stands `0.retired`, three
        /// shards of 50 files, 150 against the 64 one turn deletes. The start moves `v3` out of its place, under a
        /// number past the folder standing, and an entry handed to the store is written whatever is left to delete.
        /// Deleted behind it: 150 files and `v3`'s two, 152, with every folder that held them.
        TEST(ContentStoreTest, anOlderFormatsFolderAndARetiredOneLeftBehindAreDeletedBehindTheWrites)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
            const std::filesystem::path older = folder / "v3";
            std::filesystem::create_directories(older / "0" / "01");
            writeAll(older / "0" / "01" / "0123456789abcdeffedcba9876543210", { 'x' });
            writeAll(older / "versions", { 'x' });
            std::filesystem::create_directories(folder / "v5");
            writeAll(folder / "v5" / "kept", { 'x' });
            // No format's folder: a name that is no "v" and a number as the store writes one, and a file under one.
            for (const char* const name : { "v03", "v3x", "3", "v" })
                std::filesystem::create_directories(folder / name);
            writeAll(folder / "v2", { 'x' });

            const std::filesystem::path left = folder / "v4" / "tmp" / "0.retired";
            for (const char* const shard : { "aa", "bb", "cc" })
            {
                std::filesystem::create_directories(left / shard);
                for (std::uint32_t at = 0; at < 50; ++at)
                    writeAll(left / shard / std::to_string(at), { 'x' });
            }
            ASSERT_GT(150u, Store::sRetiredMostATurn) << "more than one turn deletes";

            Store store(folder, sPolicy);
            store.write(
                Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payloadOf(16, 1), .mSegmentEnds = {} });
            store.flush();
            EXPECT_FALSE(std::filesystem::exists(older)) << "retired by the start itself";
            EXPECT_TRUE(std::filesystem::exists(store.pathOf(sKey, sFact, 3)));
            EXPECT_EQ(store.getStats().mWritten, 1u);

            store.flushRetired();
            EXPECT_EQ(store.getStats().mOutdated, 152u);
            EXPECT_EQ(countRetired(folder), 0u);
            EXPECT_TRUE(std::filesystem::exists(folder / "v5" / "kept")) << "a newer format's folder";
            for (const char* const name : { "v03", "v3x", "3", "v", "v2" })
                EXPECT_TRUE(std::filesystem::exists(folder / name)) << name;
            EXPECT_TRUE(std::filesystem::exists(store.pathOf(sKey, sFact, 3)));
        }

        /// **A write of a key whose file stands writes nothing**: a key is its entry's whole input, so the file holds
        /// the same bytes in a real store and another here, to show it was not written; its time stays.
        TEST(ContentStoreTest, aWriteOfAKeyWhoseFileStandsWritesNothing)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            const auto now = std::filesystem::file_time_type::clock::now();
            const Misc::ByteBuffer first = payloadOf(16, 1);
            {
                Store store(folder, sPolicy);
                store.write(
                    Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = first, .mSegmentEnds = {} });
            }

            Store again(folder, sPolicy);
            again.flush();
            const std::filesystem::path path = again.pathOf(sKey, sFact, 3);
            std::filesystem::last_write_time(path, now - std::chrono::hours(48));
            again.write(
                Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payloadOf(16, 2), .mSegmentEnds = {} });
            again.flush();

            EXPECT_EQ(again.getStats().mWritten, 0u);
            EXPECT_LT(std::filesystem::last_write_time(path), now - std::chrono::hours(47)) << "the file was touched";
            const std::vector<char> file = readAll(path);
            ASSERT_EQ(file.size(), first.size() + sTailBytes);
            EXPECT_EQ(std::memcmp(file.data(), first.data(), first.size()), 0) << "the file was written again";
        }

        /// **A discarded entry is gone from its folder once the store's thread has refused it**, and counted refused.
        TEST(ContentStoreTest, aDiscardedEntryIsGoneFromItsFolder)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            Store store(folder, sPolicy);
            store.write(
                Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payloadOf(16, 1), .mSegmentEnds = {} });
            store.flush();
            ASSERT_TRUE(std::filesystem::exists(store.pathOf(sKey, sFact, 3)));

            store.discard(sKey, sFact, 3);
            store.flush();
            Misc::ByteBuffer read;
            EXPECT_FALSE(std::filesystem::exists(store.pathOf(sKey, sFact, 3)));
            EXPECT_FALSE(store.read(sKey, sFact, 3, read));
            EXPECT_EQ(store.getStats().mRefused, 1u);
        }

        /// **An empty queue admits any write, and a writer that reaches the disk never drops one**: one
        /// payload past the queue's bound, the queue empty, is written; and two that together pass it,
        /// written from a reach to the disk, are both written, the second waiting for room where the
        /// first still stood in the queue.
        TEST(ContentStoreTest, anEmptyQueueAdmitsAnyWriteAndADiskWriterNeverDrops)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            Store store(folder, sSmallQueue);
            store.write(Filed{ .mKey = sKey,
                .mKind = sFact,
                .mVersion = 3,
                .mPayload = payloadOf(sSmallQueue.mQueuedBytesMost + 1, 0),
                .mSegmentEnds = {} });
            store.flush();
            EXPECT_EQ(store.getStats().mWritten, 1u);
            EXPECT_EQ(store.getStats().mDropped, 0u);
            EXPECT_TRUE(std::filesystem::exists(store.pathOf(sKey, sFact, 3)));

            const std::size_t half = sSmallQueue.mQueuedBytesMost / 2 + 1;
            store.write(Filed{
                .mKey = sOther, .mKind = sFact, .mVersion = 3, .mPayload = payloadOf(half, 1), .mSegmentEnds = {} });
            const Key third{ .mHash = { 3, 4 } };
            store.write(Filed{
                .mKey = third, .mKind = sFact, .mVersion = 3, .mPayload = payloadOf(half, 2), .mSegmentEnds = {} });
            store.flush();
            const Stats stats = store.getStats();
            EXPECT_EQ(stats.mWritten, 3u);
            EXPECT_EQ(stats.mDropped, 0u);
            EXPECT_TRUE(std::filesystem::exists(store.pathOf(third, sFact, 3)));
        }

        /// **A file beside the entries is written whole on the store's thread and counted as an entry's write is**: an
        /// entry and a file of three bytes handed after it are two writes, the file standing in the entries' folder
        /// as it was handed, and written again it holds the later bytes; a name a folder already stands under is a
        /// write dropped, which no caller waited on.
        TEST(ContentStoreTest, aFileBesideTheEntriesIsWrittenInItsTurn)
        {
            Store store(TestingOpenMW::currentTestDirPath() / "store", sPolicy);
            store.write(Filed{ .mKey = sKey,
                .mKind = sFact,
                .mVersion = 1,
                .mPayload = Misc::ByteBuffer{ std::byte{ 9 } },
                .mSegmentEnds = {} });
            store.writeBeside("kept.records", Misc::ByteBuffer{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 } });
            store.flush();
            EXPECT_EQ(store.getStats().mWritten, 2u);
            EXPECT_EQ(store.getStats().mWrittenBytes, 4u) << "the entry's one byte and the file's three";
            const auto read = [&] {
                std::ifstream file(store.getDirectory() / "kept.records", std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            };
            EXPECT_EQ(read(), "\x01\x02\x03");

            store.writeBeside("kept.records", Misc::ByteBuffer{ std::byte{ 4 } });
            std::filesystem::create_directories(store.getDirectory() / "taken");
            store.writeBeside("taken", Misc::ByteBuffer{ std::byte{ 5 } });
            store.flush();
            EXPECT_EQ(read(), "\x04");
            EXPECT_EQ(store.getStats().mWritten, 3u);
            EXPECT_EQ(store.getStats().mDropped, 1u);
            EXPECT_EQ(store.getStats().mWrittenBytes, 5u) << "a write dropped wrote nothing";
            EXPECT_TRUE(std::filesystem::is_directory(store.getDirectory() / "taken"));
            EXPECT_EQ(store.getStats().mSuperseded, 0u) << "each was written before the next of its name was handed";

            // **One file of a name waits at the most**: 1000 of one name handed back to back, each a byte, are each
            // written or passed over by a later one, never both and never neither, and the file is the last handed.
            const Stats before = store.getStats();
            for (std::uint32_t at = 0; at < 1000; ++at)
                store.writeBeside("kept.records", Misc::ByteBuffer{ static_cast<std::byte>(at & 0xffu) });
            store.flush();
            const Stats after = store.getStats();
            EXPECT_EQ((after.mWritten - before.mWritten) + (after.mSuperseded - before.mSuperseded), 1000u);
            EXPECT_EQ(read(), std::string(1, static_cast<char>(999 & 0xff)));
        }

        /// **A payload past the queue's bound is filed in its turn, whatever comes behind it**: a writer of small
        /// entries keeps the queue busy, and an entry past the bound is written beside it, its writer back within
        /// seconds. Admitted only into an empty queue, it waited for as long as the small ones came, each of which
        /// fitted the room the store's thread made and was filed ahead of it.
        TEST(ContentStoreTest, aPayloadPastTheBoundIsFiledInItsTurnBesideSmallWriters)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            Store store(folder, sSmallQueue);
            std::atomic<bool> done{ false };
            std::atomic<std::uint64_t> written{ 0 };
            bool filed = false;
            {
                const std::jthread small([&] {
                    for (std::uint64_t at = 0; !done.load(); ++at)
                    {
                        store.write(Filed{ .mKey = Key{ .mHash = { 7, at } },
                            .mKind = sFact,
                            .mVersion = 3,
                            .mPayload = payloadOf(64, 1),
                            .mSegmentEnds = {} });
                        ++written;
                    }
                });
                while (written.load() < 8)
                    std::this_thread::yield();
                std::future<void> large = std::async(std::launch::async, [&] {
                    store.write(Filed{ .mKey = sKey,
                        .mKind = sFact,
                        .mVersion = 3,
                        .mPayload = payloadOf(sSmallQueue.mQueuedBytesMost + 1, 0),
                        .mSegmentEnds = {} });
                });
                filed = large.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
                done = true;
            }
            EXPECT_TRUE(filed) << "a payload past the bound waited behind the writers that came after it";
            store.flush();
            EXPECT_TRUE(std::filesystem::exists(store.pathOf(sKey, sFact, 3)));
            EXPECT_EQ(store.getStats().mDropped, 0u);
        }

        /// **Two writers on one store drop nothing that reaches the disk.** Each round starts with the queue empty
        /// and the store's thread idle, and the two write at once an entry of more than half the queue's bound,
        /// so the second waits for room behind the first. A write queued and announced to the store's thread in
        /// two lock holds let the second writer read a queue that held work beside a thread that said it had
        /// none, and drop its entry as one no thread would make room for. 2 × 256 writes, every one written.
        TEST(ContentStoreTest, twoWritersOnASmallQueueDropNothingThatReachesTheDisk)
        {
            constexpr std::uint64_t sRounds = 256;
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            Store store(folder, sSmallQueue);
            const Misc::ByteBuffer payload = payloadOf(sSmallQueue.mQueuedBytesMost / 2 + 1, 0);
            std::barrier rounds(2);
            const auto writeAll = [&](const std::uint64_t writer) {
                for (std::uint64_t round = 0; round < sRounds; ++round)
                {
                    rounds.arrive_and_wait();
                    store.write(Filed{ .mKey = Key{ .mHash = { writer, round } },
                        .mKind = sFact,
                        .mVersion = 3,
                        .mPayload = payload,
                        .mSegmentEnds = {} });
                    rounds.arrive_and_wait();
                    if (writer == 0)
                        store.flush();
                }
            };
            {
                const std::jthread other(writeAll, 1);
                writeAll(0);
            }
            store.flush();
            const Stats stats = store.getStats();
            EXPECT_EQ(stats.mWritten, 2 * sRounds);
            EXPECT_EQ(stats.mDropped, 0u);
        }

        /// **Two stores writing one key leave one whole entry**, as a game and a tool may: each
        /// writes whole (`Platform::writeWhole`), through a temporary of its own.
        TEST(ContentStoreTest, twoStoresWritingOneKeyLeaveOneWholeEntry)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            const Misc::ByteBuffer payload = payloadOf(sLarge, 9);
            {
                Store first(folder, sPolicy);
                Store second(folder, sPolicy);
                first.write(
                    Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payload, .mSegmentEnds = {} });
                second.write(
                    Filed{ .mKey = sKey, .mKind = sFact, .mVersion = 3, .mPayload = payload, .mSegmentEnds = {} });
            }
            EXPECT_EQ(countFiles(folder, ".partial"), 0u);

            Store reader(folder, sPolicy);
            Misc::ByteBuffer read;
            ASSERT_TRUE(reader.read(sKey, sFact, 3, read));
            EXPECT_EQ(read, payload);
        }

        /// **A file of a kind its owner does not have is refused**, as a fault: a kind is the owner's, and a store
        /// opened with three kinds wrote what a store of two finds where it looks, its file moved into the first
        /// kind's folder. Left in its own kind's folder, the store of two never opens it.
        TEST(ContentStoreTest, aKindItsOwnerDoesNotHaveIsRefused)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            {
                Store store(folder, sPolicy);
                store.write(Filed{
                    .mKey = sKey, .mKind = sShape, .mVersion = 1, .mPayload = payloadOf(16, 1), .mSegmentEnds = {} });
            }

            constexpr Policy twoKinds{ .mKindCount = 2 };
            {
                Store untouched(folder, twoKinds);
                untouched.flush();
                Misc::ByteBuffer read;
                EXPECT_FALSE(untouched.read(sKey, sFact, 1, read));
                const std::filesystem::path written
                    = folder / "v4" / "2" / "1" / "01" / "0123456789abcdeffedcba9876543210";
                EXPECT_TRUE(std::filesystem::exists(written)) << "a folder it never opens";
                EXPECT_EQ(untouched.getStats().mRefused, 0u);
                std::filesystem::create_directories(untouched.pathOf(sKey, sFact, 1).parent_path());
                std::filesystem::rename(written, untouched.pathOf(sKey, sFact, 1));
            }

            Store fewer(folder, twoKinds);
            fewer.flush();
            Misc::ByteBuffer read;
            EXPECT_FALSE(fewer.read(sKey, sFact, 1, read));
            EXPECT_FALSE(std::filesystem::exists(fewer.pathOf(sKey, sFact, 1))) << "the file stands";
            EXPECT_EQ(fewer.getStats().mRefused, 1u) << "refused at its start's load, or at the read";
        }

        /// **An entry's segments read alone, each checked against its digest** (`Store::open`): a 6000-byte payload
        /// filed in three segments ending at 1000, 5000 and 6000 opens with its table and no payload read; its middle
        /// segment reads alone as the payload's bytes 1000 to 5000, and its last two together. One byte of the middle
        /// segment changed on disk fails that read, refuses and deletes the file. An entry filed with no segment ends
        /// opens as one segment, its whole payload.
        TEST(ContentStoreTest, anEntrysSegmentsReadAloneEachCheckedAgainstItsDigest)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            const Misc::ByteBuffer payload = payloadOf(6000, 3);
            Store store(folder, sPolicy);
            store.write(Filed{ .mKey = sKey,
                .mKind = sFact,
                .mVersion = 3,
                .mPayload = payload,
                .mSegmentEnds = { 1000, 5000, 6000 } });
            store.flush();

            std::optional<Opened> opened = store.open(sKey, sFact, 3);
            ASSERT_TRUE(opened.has_value());
            ASSERT_EQ(opened->getSegmentCount(), 3u);
            EXPECT_EQ(opened->startOf(1), 1000u);
            EXPECT_EQ(opened->endOf(1), 5000u);

            Misc::ByteBuffer middle(4000);
            ASSERT_TRUE(store.readSegments(*opened, 1, 1, middle));
            EXPECT_EQ(middle, Misc::ByteBuffer(payload.begin() + 1000, payload.begin() + 5000));
            Misc::ByteBuffer tail(5000);
            ASSERT_TRUE(store.readSegments(*opened, 1, 2, tail));
            EXPECT_EQ(tail, Misc::ByteBuffer(payload.begin() + 1000, payload.end()));

            // **The bytes are counted as they are read and written**: the entry's 6000 written once, and the two
            // runs of segments read, 4000 and 5000.
            EXPECT_EQ(store.getStats().mWrittenBytes, 6000u);
            EXPECT_EQ(store.getStats().mReadBytes, 9000u);

            const std::filesystem::path path = store.pathOf(sKey, sFact, 3);
            std::vector<char> bytes = readAll(path);
            bytes[2000] ^= 1;
            writeAll(path, bytes);
            std::optional<Opened> spoiled = store.open(sKey, sFact, 3);
            ASSERT_TRUE(spoiled.has_value()) << "its table holds";
            Misc::ByteBuffer first(1000);
            EXPECT_TRUE(store.readSegments(*spoiled, 0, 1, first)) << "the first segment is whole";
            EXPECT_FALSE(store.readSegments(*spoiled, 1, 1, middle));
            EXPECT_FALSE(std::filesystem::exists(path));
            EXPECT_EQ(store.getStats().mRefused, 1u);

            const Misc::ByteBuffer small = payloadOf(16, 4);
            store.write(Filed{ .mKey = sOther, .mKind = sFact, .mVersion = 3, .mPayload = small, .mSegmentEnds = {} });
            store.flush();
            std::optional<Opened> held = store.open(sOther, sFact, 3);
            ASSERT_TRUE(held.has_value()) << "one segment where the entry states none";
            ASSERT_EQ(held->getSegmentCount(), 1u);
            Misc::ByteBuffer read(16);
            ASSERT_TRUE(store.readSegments(*held, 0, 1, read));
            EXPECT_EQ(read, small);
        }

        /// **The file format, byte for byte**: a payload of 8 bytes in two segments of 3 and 5, each segment's
        /// record, its end and its digest, then the trailer: the magic "RTXC" read as a little-endian word, format 4,
        /// the kind, the version, the key, the table's digest, the payload's length, the count of segments and a word
        /// of nought, 8 + 2 × 24 + 64 = 120 bytes, in the folder of its version under its kind's. A file a store wrote
        /// before is read by every store after, whichever owner it moved to; one segment's byte changed is refused.
        TEST(ContentStoreTest, anEntryInTheFormatIsReadAsItWasWritten)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            const std::array<std::byte, 8> payload{ std::byte{ 1 }, std::byte{ 2 }, std::byte{ 3 }, std::byte{ 4 },
                std::byte{ 5 }, std::byte{ 6 }, std::byte{ 7 }, std::byte{ 8 } };
            const auto digestOf = [](std::span<const std::byte> bytes) {
                Misc::HashState digest;
                digest.add(bytes);
                return digest.getWords();
            };

            struct Record
            {
                std::uint64_t mEnd;
                Misc::DigestWords mDigest;
            };
            static_assert(sizeof(Record) == sRecordBytes);
            const std::array<Record, 2> table{ Record{ .mEnd = 3, .mDigest = digestOf(std::span(payload).first(3)) },
                Record{ .mEnd = 8, .mDigest = digestOf(std::span(payload).subspan(3)) } };

            struct Trailer
            {
                std::uint32_t mMagic;
                std::uint32_t mFormat;
                std::uint32_t mKind;
                std::uint32_t mVersion;
                Misc::DigestWords mKey;
                Misc::DigestWords mTableDigest;
                std::uint64_t mPayloadBytes;
                std::uint32_t mSegments;
                std::uint32_t mReserved;
            };
            static_assert(sizeof(Trailer) == sTrailerBytes);
            const Trailer trailer{ .mMagic = 0x43585452u,
                .mFormat = 4,
                .mKind = sMean,
                .mVersion = 7,
                .mKey = sKey.mHash,
                .mTableDigest = digestOf(std::as_bytes(std::span(table))),
                .mPayloadBytes = payload.size(),
                .mSegments = 2,
                .mReserved = 0 };

            std::vector<char> bytes(payload.size() + sizeof(table) + sizeof(trailer));
            std::memcpy(bytes.data(), payload.data(), payload.size());
            std::memcpy(bytes.data() + payload.size(), table.data(), sizeof(table));
            std::memcpy(bytes.data() + payload.size() + sizeof(table), &trailer, sizeof(trailer));
            ASSERT_EQ(bytes.size(), 120u);

            {
                Store store(folder, sPolicy);
                store.flush();
                EXPECT_EQ(store.pathOf(sKey, sMean, 7),
                    folder / "v4" / "1" / "7" / "01" / "0123456789abcdeffedcba9876543210");
                std::filesystem::create_directories(store.pathOf(sKey, sMean, 7).parent_path());
                writeAll(store.pathOf(sKey, sMean, 7), bytes);

                Misc::ByteBuffer read;
                ASSERT_TRUE(store.read(sKey, sMean, 7, read));
                EXPECT_EQ(read, Misc::ByteBuffer(payload.begin(), payload.end()));

                // And what a store writes for the same entry in two segments is this file, byte for byte.
                store.discard(sKey, sMean, 7);
                store.flush();
                store.write(Filed{ .mKey = sKey,
                    .mKind = sMean,
                    .mVersion = 7,
                    .mPayload = Misc::ByteBuffer(payload.begin(), payload.end()),
                    .mSegmentEnds = { 3, 8 } });
                store.flush();
                EXPECT_EQ(readAll(store.pathOf(sKey, sMean, 7)), bytes);
            }

            // Spoiled before the next store starts, which would hold the small entry in memory from its start.
            bytes[5] ^= 1;
            writeAll(folder / "v4" / "1" / "7" / "01" / "0123456789abcdeffedcba9876543210", bytes);
            Store again(folder, sPolicy);
            again.flush();
            Misc::ByteBuffer read;
            EXPECT_FALSE(again.read(sKey, sMean, 7, read)) << "the second segment's byte";
            EXPECT_EQ(again.getStats().mRefused, 1u);
        }
    }
}
