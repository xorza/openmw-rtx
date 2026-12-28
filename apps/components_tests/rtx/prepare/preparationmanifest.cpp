#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <latch>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <components/contentstore/store.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/prepare/filestamps.hpp>
#include <components/rtx/prepare/preparationmanifest.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/passkit/stampedrecords.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t sSignature = 0x1234;

        /// The manifest's kind, as its file states it, and its digest's bytes at a file's end.
        constexpr RecordFileKind sKind{ .mMagic = 0x4d585452, .mFormat = 5, .mName = "prepared" };
        constexpr std::size_t sDigestBytes = 16;

        void write(const std::filesystem::path& path, const std::span<const std::byte> bytes)
        {
            ASSERT_TRUE(Platform::writeWhole(path, bytes, Platform::Durability::Whole).isOk());
        }

        /// Writes `manifest` at `path` as it stands, and answers the file's bytes less its digest.
        Misc::ByteBuffer writeAt(const std::filesystem::path& path, PreparationManifest& manifest)
        {
            Misc::ByteBuffer bytes = manifest.serialise(sSignature);
            write(path, bytes);
            bytes.resize(bytes.size() - sDigestBytes);
            return bytes;
        }

        /// How many entries the manifest read from `unsealed`, sealed and written at `path`, holds.
        std::size_t sizeOfSealed(const std::filesystem::path& path, Misc::ByteBuffer unsealed)
        {
            RecordFile::seal(unsealed, sKind);
            write(path, unsealed);
            return PreparationManifest::read(path, sSignature).size();
        }

        template <class T>
        void patch(Misc::ByteBuffer& bytes, const std::size_t at, const T value)
        {
            std::memcpy(bytes.data() + at, &value, sizeof(T));
        }

        template <class T>
        T valueAt(const Misc::ByteBuffer& bytes, const std::size_t at)
        {
            T value{};
            std::memcpy(&value, bytes.data() + at, sizeof(T));
            return value;
        }

        std::size_t countOf(std::string_view text, std::string_view part)
        {
            std::size_t count = 0;
            for (std::size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + 1))
                ++count;
            return count;
        }

        constexpr StoredKey sShared{ .mKey = { { 0x1111222233334444ull, 0x5555666677778888ull } },
            .mPass = ContentPassId::FileFacts };
        constexpr StoredKey sOwn{ .mKey = { { 0x9999aaaabbbbccccull, 0xddddeeeeffff0000ull } },
            .mPass = ContentPassId::FileFacts };

        /// **What is written is read back under the same signature, and nothing under another, each name
        /// and each key once**: two models' digests, files and keys come back as they went, and the
        /// texture and the key both name stand once in the file; a manifest signed by another preparation
        /// reads as empty, as one that is not there does.
        TEST(RtxPreparationManifestTest, aManifestIsReadBackUnderItsSignatureAloneEachNameOnce)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "prepared.manifest";
            PreparationManifest written;
            written.keep("meshes/a.nif",
                PreparationManifest::Entry{
                    .mDigest = 7, .mFiles = { "meshes/a.nif", "textures/shared.dds" }, .mKeys = { sShared } },
                3);
            written.keep("meshes/b.nif",
                PreparationManifest::Entry{
                    .mDigest = 9, .mFiles = { "meshes/b.nif", "textures/shared.dds" }, .mKeys = { sShared, sOwn } },
                3);
            EXPECT_TRUE(written.isChanged());
            const Misc::ByteBuffer laid = writeAt(path, written);
            EXPECT_FALSE(written.isChanged()) << "laid, its entries count as written";

            const PreparationManifest read = PreparationManifest::read(path, sSignature);
            ASSERT_EQ(read.size(), 2u);
            EXPECT_FALSE(read.isChanged());
            const std::vector<PreparationManifest::Entry> b = read.entriesOf("meshes/b.nif");
            ASSERT_EQ(b.size(), 1u);
            EXPECT_EQ(b[0].mDigest, 9u);
            EXPECT_EQ(b[0].mFiles, (std::vector<std::string>{ "meshes/b.nif", "textures/shared.dds" }));
            EXPECT_EQ(b[0].mKeys, (std::vector<StoredKey>{ sShared, sOwn }));
            ASSERT_EQ(read.entriesOf("meshes/a.nif").size(), 1u);
            EXPECT_EQ(read.entriesOf("meshes/a.nif")[0].mDigest, 7u);
            EXPECT_EQ(read.entriesOf("meshes/a.nif")[0].mKeys, std::vector<StoredKey>{ sShared });
            EXPECT_TRUE(read.entriesOf("meshes/c.nif").empty());

            const std::string_view bytes(reinterpret_cast<const char*>(laid.data()), laid.size());
            EXPECT_EQ(countOf(bytes, "textures/shared.dds"), 1u);
            EXPECT_EQ(countOf(bytes, "meshes/b.nif"), 1u) << "a model's name is its first file's";
            EXPECT_EQ(
                countOf(bytes, std::string_view(reinterpret_cast<const char*>(&sShared.mKey), sizeof(sShared.mKey))),
                1u);

            EXPECT_EQ(PreparationManifest::read(path, sSignature + 1).size(), 0u);
            EXPECT_EQ(PreparationManifest::read(path.parent_path() / "missing.manifest", sSignature).size(), 0u);
        }

        /// **Each path's stamp is asked of the source once**: three asks of one path and one of another
        /// ask the source twice, and each answer is the source's, the path's length plus forty.
        TEST(RtxKeptStampsTest, eachPathIsStampedOnce)
        {
            struct Counted final : FileStamps
            {
                std::optional<FileStamp> stampOf(VFS::Path::NormalizedView path) override
                {
                    ++mAsked;
                    return FileStamp{ .mStamp = path.value().size() + 40 };
                }
                std::size_t mAsked = 0;
            };
            Counted source;
            KeptStamps kept(source);
            EXPECT_EQ(kept.stampOf(VFS::Path::NormalizedView("textures/a.dds"))->mStamp, 54u);
            EXPECT_EQ(kept.stampOf(VFS::Path::NormalizedView("textures/a.dds"))->mStamp, 54u);
            EXPECT_EQ(kept.stampOf(VFS::Path::NormalizedView("meshes/b.nif"))->mStamp, 52u);
            EXPECT_EQ(kept.stampOf(VFS::Path::NormalizedView("textures/a.dds"))->mStamp, 54u);
            EXPECT_EQ(source.mAsked, 2u);
        }

        /// **Every thread has one answer for a path, whichever asked first**: two threads ask 200 paths at once of a
        /// source that never answers alike twice, as a file written between the two asks. Each path is one stamp on
        /// both, asked of the source twice at the most, and nothing on both for the path no file stands at.
        TEST(RtxKeptStampsTest, twoThreadsHaveOneStampOfAPath)
        {
            struct Moving final : FileStamps
            {
                std::optional<FileStamp> stampOf(VFS::Path::NormalizedView path) override
                {
                    const std::uint64_t asked = mAsked.fetch_add(1, std::memory_order_relaxed);
                    std::this_thread::yield();
                    if (path.value() == "textures/7.dds")
                        return std::nullopt;
                    return FileStamp{ .mStamp = asked + 1 };
                }
                std::atomic<std::uint64_t> mAsked{ 0 };
            };
            Moving source;
            KeptStamps kept(source);
            constexpr std::size_t paths = 200;
            std::latch both(2);
            std::array<std::vector<std::uint64_t>, 2> stamps;
            {
                std::array<std::jthread, 2> threads;
                for (std::size_t at = 0; at < 2; ++at)
                    threads[at] = std::jthread([&, at] {
                        both.arrive_and_wait();
                        for (std::size_t index = 0; index < paths; ++index)
                        {
                            const std::string path = "textures/" + std::to_string(index) + ".dds";
                            const std::optional<FileStamp> stamp
                                = kept.stampOf(VFS::Path::NormalizedView(path.c_str()));
                            stamps[at].push_back(stamp.has_value() ? stamp->mStamp : 0);
                        }
                    });
            }
            EXPECT_EQ(stamps[0], stamps[1]);
            ASSERT_EQ(stamps[0].size(), paths);
            EXPECT_EQ(std::ranges::count(stamps[0], std::uint64_t{ 0 }), 1);
            EXPECT_EQ(stamps[0][7], 0u);
            EXPECT_GE(source.mAsked.load(), paths);
            EXPECT_LE(source.mAsked.load(), 2 * paths);
        }

        /// **A file that claims more than it holds reads as empty**, though its digest holds: a count of names, or of
        /// keys, of four billion in a file of a few dozen bytes, which is never an allocation of that many, and an
        /// entry whose file is an index past the names or whose key is one past the keys.
        TEST(RtxPreparationManifestTest, aFileThatClaimsMoreThanItHoldsReadsAsEmpty)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "prepared.manifest";
            PreparationManifest written;
            written.keep("m", PreparationManifest::Entry{ .mDigest = 1, .mFiles = { "f" }, .mKeys = { sOwn } }, 0);
            const Misc::ByteBuffer bytes = writeAt(path, written);
            const auto patched = [&](const std::size_t at, const std::uint32_t value) {
                Misc::ByteBuffer copy = bytes;
                patch(copy, at, value);
                return sizeOfSealed(path, std::move(copy));
            };

            // Magic, format and signature, then the count of names, the two names of a length and one
            // character each, and the count of keys; the file ends with the entry's one file, an index, its
            // count of keys, and its one key, an index.
            const std::size_t namesAt = 4 + 4 + 8;
            const std::size_t keysAt = namesAt + 4 + 2 * (4 + 1);
            ASSERT_EQ(valueAt<std::uint32_t>(bytes, namesAt), 2u) << "the layout this test reads is the one laid";
            ASSERT_EQ(valueAt<std::uint32_t>(bytes, keysAt), 1u) << "the layout this test reads is the one laid";
            EXPECT_EQ(patched(namesAt, 0xffffffffu), 0u);
            EXPECT_EQ(patched(keysAt, 0xffffffffu), 0u);
            EXPECT_EQ(patched(bytes.size() - 12, 2u), 0u) << "an index past the two names";
            EXPECT_EQ(patched(bytes.size() - 4, 1u), 0u) << "an index past the one key";
            EXPECT_EQ(patched(bytes.size() - 4, 0u), 1u) << "the file as laid";

            // **And a name no path of the game's spells**: the first name's one character made a
            // capital, which a normalized path never holds, and the digest's view would throw on.
            Misc::ByteBuffer upper = bytes;
            ASSERT_EQ(upper[namesAt + 4 + 4], std::byte{ 'm' }) << "the layout this test reads is the one laid";
            upper[namesAt + 4 + 4] = std::byte{ 'M' };
            EXPECT_EQ(sizeOfSealed(path, std::move(upper)), 0u) << "a name not normalized";

            // **And a file whose digest does not hold**, the bytes as laid under a digest of nought.
            Misc::ByteBuffer unsealed = bytes;
            unsealed.resize(unsealed.size() + sDigestBytes, std::byte{ 0 });
            write(path, unsealed);
            EXPECT_EQ(PreparationManifest::read(path, sSignature).size(), 0u);
        }

        /// **A model is kept until no run named it for `sRecordUnnamedDaysMost` days, and a naming is a change
        /// once a day**: named on day 11 where it was filed on day 10, the manifest changed, and named on
        /// day 11 again it did not; dropped on day 42, 31 days on, and kept on day 41.
        TEST(RtxPreparationManifestTest, aModelStandsUntilNoRunNamedItForAMonth)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "prepared.manifest";
            PreparationManifest written;
            written.keep("m", PreparationManifest::Entry{ .mDigest = 1, .mFiles = { "f" } }, 10);
            writeAt(path, written);

            PreparationManifest read = PreparationManifest::read(path, sSignature);
            read.name("m", 1, 10);
            EXPECT_FALSE(read.isChanged()) << "named on the day it was";
            read.name("m", 2, 11);
            EXPECT_FALSE(read.isChanged()) << "a digest the model has no entry of";
            read.name("m", 1, 11);
            EXPECT_TRUE(read.isChanged());
            writeAt(path, read);

            PreparationManifest again = PreparationManifest::read(path, sSignature);
            again.name("m", 1, 11);
            EXPECT_FALSE(again.isChanged());
            again.dropUnnamed(11 + sRecordUnnamedDaysMost);
            EXPECT_EQ(again.size(), 1u);
            EXPECT_FALSE(again.isChanged());
            again.dropUnnamed(12 + sRecordUnnamedDaysMost);
            EXPECT_EQ(again.size(), 0u);
            EXPECT_TRUE(again.isChanged());
        }

        /// Every file stamped `mStamp`, which a test moves to say a file changed.
        struct FixedStamps final : FileStamps
        {
            std::optional<FileStamp> stampOf(VFS::Path::NormalizedView) override
            {
                return FileStamp{ .mStamp = mStamp };
            }
            std::uint64_t mStamp = 5;
        };

        /// **A model stands where its files' stamps match and the store holds every key its walk filed**:
        /// filed with two keys the store holds, it stands; with one of them deleted, as a store refuses a
        /// file, it does not; and a stamp that moved is no match whatever the store holds.
        TEST(RtxPreparationManifestTest, aModelStandsOnlyWhereTheStoreHoldsEveryKeyItFiled)
        {
            FixedStamps stamps;
            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            for (const StoredKey& key : { sShared, sOwn })
                store.write(ContentStore::Filed{ .mKey = key.mKey,
                    .mKind = storeKindOf(ContentPassId::FileFacts),
                    .mVersion = FileFactsPass::sVersion,
                    .mPayload = Misc::ByteBuffer{ std::byte{ 1 } },
                    .mSegmentEnds = {} });
            store.flush();

            const std::vector<std::string> files{ "meshes/m.nif" };
            PreparationManifest manifest;
            manifest.keep("meshes/m.nif",
                PreparationManifest::Entry{ .mDigest = PreparationManifest::digestOf(files, stamps),
                    .mFiles = files,
                    .mKeys = { sShared, sOwn } },
                0);
            EXPECT_TRUE(manifest.standingDigest("meshes/m.nif", stamps, store).has_value());

            std::filesystem::remove(store.pathOf(sOwn.mKey, storeKindOf(sOwn.mPass)));
            ContentStore::Store reopened(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            EXPECT_FALSE(manifest.standingDigest("meshes/m.nif", stamps, reopened).has_value())
                << "a key the store lost";

            manifest.keep("meshes/m.nif",
                PreparationManifest::Entry{
                    .mDigest = PreparationManifest::digestOf(files, stamps), .mFiles = files, .mKeys = { sShared } },
                0);
            EXPECT_TRUE(manifest.standingDigest("meshes/m.nif", stamps, reopened).has_value());
            stamps.mStamp = 6;
            EXPECT_FALSE(manifest.standingDigest("meshes/m.nif", stamps, reopened).has_value()) << "a stamp that moved";
        }

        /// **A model walked from two installs stands from either, and holds at most `sRecordsPerKeyMost`
        /// entries**: the same files stamped by two installs' archives are two entries, each standing while
        /// its install's stamps are the ones answered, read back as written; a model re-walked from files of a
        /// digest it has replaces that entry; past the bound the least recently named goes, the earlier filed
        /// of two named the same day.
        TEST(RtxPreparationManifestTest, aModelStandsFromEveryInstallItWasWalkedFrom)
        {
            struct Install final : FileStamps
            {
                std::optional<FileStamp> stampOf(VFS::Path::NormalizedView) override
                {
                    return FileStamp{ .mStamp = mStamp };
                }
                std::uint64_t mStamp = 0;
            };
            Install stamps;
            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            const std::vector<std::string> files{ "meshes/m.nif", "textures/t.dds" };
            const auto filed = [&](std::uint64_t install) {
                stamps.mStamp = install;
                return PreparationManifest::Entry{ .mDigest = PreparationManifest::digestOf(files, stamps),
                    .mFiles = files };
            };
            const PreparationManifest::Entry vanilla = filed(100);
            const PreparationManifest::Entry repack = filed(200);
            ASSERT_NE(vanilla.mDigest, repack.mDigest);

            PreparationManifest manifest;
            manifest.keep("meshes/m.nif", vanilla, 1);
            manifest.keep("meshes/m.nif", repack, 2);
            stamps.mStamp = 100;
            EXPECT_EQ(manifest.standingDigest("meshes/m.nif", stamps, store), vanilla.mDigest);
            stamps.mStamp = 200;
            EXPECT_EQ(manifest.standingDigest("meshes/m.nif", stamps, store), repack.mDigest);
            stamps.mStamp = 300;
            EXPECT_FALSE(manifest.standingDigest("meshes/m.nif", stamps, store).has_value());

            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "prepared.manifest";
            writeAt(path, manifest);
            const PreparationManifest read = PreparationManifest::read(path, sSignature);
            EXPECT_EQ(read.size(), 2u);
            const std::vector<PreparationManifest::Entry> both = read.entriesOf("meshes/m.nif");
            ASSERT_EQ(both.size(), 2u);
            EXPECT_EQ(both[0].mDigest, std::min(vanilla.mDigest, repack.mDigest));
            EXPECT_EQ(both[1].mDigest, std::max(vanilla.mDigest, repack.mDigest));

            // Re-walked from the vanilla files, now with a key the store holds: that entry is replaced, not added.
            store.write(ContentStore::Filed{ .mKey = sOwn.mKey,
                .mKind = storeKindOf(ContentPassId::FileFacts),
                .mVersion = FileFactsPass::sVersion,
                .mPayload = Misc::ByteBuffer{ std::byte{ 1 } },
                .mSegmentEnds = {} });
            store.flush();
            PreparationManifest::Entry rewalked = vanilla;
            rewalked.mKeys = { sOwn };
            manifest.keep("meshes/m.nif", rewalked, 3);
            EXPECT_EQ(manifest.size(), 2u);
            ASSERT_EQ(manifest.entriesOf("meshes/m.nif").size(), 2u);

            // Installs 300 and 400 fill the bound of four, and 500 passes it: the repack's entry, named on day 2,
            // goes, and the vanilla one, named on day 3, stays.
            static_assert(sRecordsPerKeyMost == 4);
            manifest.keep("meshes/m.nif", filed(300), 4);
            manifest.keep("meshes/m.nif", filed(400), 4);
            EXPECT_EQ(manifest.size(), 4u);
            manifest.keep("meshes/m.nif", filed(500), 4);
            EXPECT_EQ(manifest.size(), 4u);
            stamps.mStamp = 200;
            EXPECT_FALSE(manifest.standingDigest("meshes/m.nif", stamps, store).has_value());
            stamps.mStamp = 100;
            EXPECT_EQ(manifest.standingDigest("meshes/m.nif", stamps, store), vanilla.mDigest);

            // Named on day 4 too, the vanilla entry ties with the three installs' entries, and of the four it was
            // filed earliest, re-walked on day 3: it goes, and the three stay.
            manifest.name("meshes/m.nif", vanilla.mDigest, 4);
            manifest.keep("meshes/m.nif", filed(600), 4);
            EXPECT_EQ(manifest.size(), 4u);
            stamps.mStamp = 100;
            EXPECT_FALSE(manifest.standingDigest("meshes/m.nif", stamps, store).has_value());
            for (const std::uint64_t standing : std::array<std::uint64_t, 4>{ 300, 400, 500, 600 })
            {
                stamps.mStamp = standing;
                EXPECT_TRUE(manifest.standingDigest("meshes/m.nif", stamps, store).has_value()) << standing;
            }
        }

        /// **A file with more entries for a model than a manifest keeps, or two of one digest, reads as empty**:
        /// no filing leaves either, and both would hold a model past what `keep` allows.
        TEST(RtxPreparationManifestTest, aFileWithTooManyOrRepeatedEntriesForAModelReadsAsEmpty)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "prepared.manifest";
            PreparationManifest written;
            written.keep("m", PreparationManifest::Entry{ .mDigest = 1, .mFiles = { "f" } }, 0);
            written.keep("m", PreparationManifest::Entry{ .mDigest = 2, .mFiles = { "f" } }, 0);
            const Misc::ByteBuffer bytes = writeAt(path, written);
            ASSERT_EQ(PreparationManifest::read(path, sSignature).size(), 2u) << "the file as laid";

            // The entries close the file, each its digest, its day, one file and no keys: 8 + 4 + 4 + 4 + 4 bytes,
            // after the count of them in a byte. The second's digest made the first's is two entries of one digest.
            constexpr std::size_t entryBytes = 8 + 4 + 4 + 4 + 4;
            ASSERT_EQ(bytes[bytes.size() - 2 * entryBytes - 1], std::byte{ 2 })
                << "the layout this test reads is the one laid";
            Misc::ByteBuffer repeated = bytes;
            patch(repeated, repeated.size() - entryBytes, valueAt<std::uint64_t>(bytes, bytes.size() - 2 * entryBytes));
            EXPECT_EQ(sizeOfSealed(path, std::move(repeated)), 0u);

            PreparationManifest full;
            for (std::uint64_t digest = 1; digest <= sRecordsPerKeyMost; ++digest)
                full.keep("m", PreparationManifest::Entry{ .mDigest = digest, .mFiles = { "f" } }, 0);
            // One entry more, a copy of the last with a digest of its own, and the count of entries one up.
            Misc::ByteBuffer more = writeAt(path, full);
            const std::size_t countAt = more.size() - sRecordsPerKeyMost * entryBytes - 1;
            ASSERT_EQ(more[countAt], std::byte{ sRecordsPerKeyMost }) << "the layout this test reads is the one laid";
            const Misc::ByteBuffer last(more.end() - entryBytes, more.end());
            more.insert(more.end(), last.begin(), last.end());
            patch(more, more.size() - entryBytes, std::uint64_t{ 99 });
            more[countAt] = std::byte{ sRecordsPerKeyMost + 1 };
            EXPECT_EQ(sizeOfSealed(path, std::move(more)), 0u);
        }
    }
}
