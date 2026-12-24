#include "store.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <components/debug/debuglog.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/platform/filestat.hpp>
#include <components/platform/folder.hpp>
#include <components/platform/wholefile.hpp>

namespace ContentStore
{
    struct Asked
    {
        Key mKey;
        std::uint32_t mKind = 0;
        std::uint32_t mVersion = 0;
    };

    namespace
    {
        /// What an entry's file ends with, after its payload and its segments' table: the payload's own length, the
        /// table's length and digest, as `PipelineCache` writes its own, because a file a power loss zeroed after its
        /// rename, or one cut short, passes every check of the fields before them. Written `Durability::Whole` and not
        /// synced: the digests find what a sync would have kept, and thousands of entries a load would each wait on
        /// the disk. At the end and not the front, as Parquet puts its footer: a read takes the whole file into the
        /// buffer the payload is handed in and drops the table and the trailer by a resize, where a header taken off
        /// the front moved every byte after it.
        struct EntryTrailer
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

        static_assert(sizeof(EntryTrailer) == 64, "the trailer carries no padding");

        /// One segment of the payload in the table before the trailer: where it ends, and its bytes' digest.
        struct SegmentRecord
        {
            std::uint64_t mEnd;
            Misc::DigestWords mDigest;
        };

        static_assert(sizeof(SegmentRecord) == 24, "a segment's record carries no padding");

        /// The bytes a file holds past its payload for `segments` segments: their table and the trailer.
        std::uint64_t tailBytesOf(const std::uint32_t segments)
        {
            return std::uint64_t{ segments } * sizeof(SegmentRecord) + sizeof(EntryTrailer);
        }

        /// Whether the file at `path` counts as an entry before anything of it is read: one `stat`, and at least a
        /// trailer long. **The one test `holds` and a write share**: a file a fault cut shorter, the empty one an
        /// unsynced rename leaves after a power loss among them, is held by neither, so the write that follows a
        /// `holds` that answered no writes over it.
        bool entryStands(const std::filesystem::path& path)
        {
            const Result<Platform::FileStat, std::error_code> stat = Platform::statOf(path);
            return stat.isOk() && stat.value().mSize >= sizeof(EntryTrailer);
        }

        /// "RTXC", read as a little-endian word: the ray tracer's store had the format first, and a magic of
        /// another would have refused every entry it holds.
        constexpr std::uint32_t sMagic = 0x43585452u;

        /// **The one check of a trailer**, a whole read's and an opened entry's: the check that failed, or nothing
        /// where it holds for the entry `asked` and a file of `fileBytes`. The table's and the segments' digests are
        /// the read's alone, which has them.
        std::string_view checkTrailer(const EntryTrailer& trailer, const Asked& asked, const std::uint64_t fileBytes)
        {
            if (trailer.mMagic != sMagic)
                return "its magic";
            // **A format past this build's is refused as a fault is, and not left standing**: the build that wrote
            // it reads this build's, so the entry made again in its place serves both, where a file left standing
            // had this build make its entry again at every start, a write passing over a key whose file stands.
            if (trailer.mFormat < Store::sEntryFormatOldest || trailer.mFormat > Store::sEntryFormat)
                return "its format";
            if (trailer.mKey != asked.mKey.mHash)
                return "its key";
            // The key is made of its maker's name and version and the file stands in its kind's folder, so a file
            // that names another kind or version is a fault in the file, and not another's entry.
            if (trailer.mKind != asked.mKind)
                return "its kind";
            if (trailer.mVersion != asked.mVersion)
                return "its version";
            if (trailer.mSegments == 0 || trailer.mSegments > sSegmentsMost || trailer.mReserved != 0)
                return "its segments";
            const std::uint64_t tail = tailBytesOf(trailer.mSegments);
            if (fileBytes < tail || trailer.mPayloadBytes != fileBytes - tail)
                return "its length";
            // On every path, the ranged read's among them, which takes a buffer by what the trailer says.
            if (trailer.mPayloadBytes > Store::sPayloadMost)
                return "its size";
            return {};
        }

        /// What a read of a part of an entry's file came to.
        enum class Read : std::uint8_t
        {
            Whole,

            /// The file ended first: an entry cut short, which is refused.
            Short,

            /// The system failed the read: a miss, said once a session.
            Failed,
        };

        /// Reads `into`'s length of `file` at `offset`, `failed` the system's word where it failed.
        Read readAt(const Platform::File::ScopedHandle& file, const std::uint64_t offset,
            const std::span<std::byte> into, std::error_code& failed)
        {
            const Result<std::size_t, std::error_code> read
                = Platform::File::readAt(file, offset, into.data(), into.size());
            if (read.isOk())
                return read.value() == into.size() ? Read::Whole : Read::Short;
            failed = read.error();
            return Read::Failed;
        }

        /// The read of a trailer off an opened entry's file: the last `sizeof(EntryTrailer)` bytes of `file`,
        /// `fileBytes` long.
        Read readTail(const Platform::File::ScopedHandle& file, const std::uint64_t fileBytes, EntryTrailer& trailer,
            std::error_code& failed)
        {
            if (fileBytes < sizeof(trailer))
                return Read::Short;
            return readAt(file, fileBytes - sizeof(trailer), std::as_writable_bytes(std::span(&trailer, 1)), failed);
        }

        Misc::DigestWords digestOf(std::span<const std::byte> payload)
        {
            Misc::HashState state;
            state.add(payload);
            return state.getWords();
        }

        /// **The one check of a table**, a whole read's and an opened entry's, of `records`, the trailer's count of
        /// them: the check that failed, or nothing where its digest holds and its ends never fall, pass the payload's
        /// length or stop short of it.
        std::string_view checkTable(const EntryTrailer& trailer, const std::span<const SegmentRecord> records)
        {
            if (digestOf(std::as_bytes(records)) != trailer.mTableDigest)
                return "its table's digest";

            std::uint64_t start = 0;
            for (const SegmentRecord& record : records)
            {
                if (record.mEnd < start || record.mEnd > trailer.mPayloadBytes)
                    return "its segments";
                start = record.mEnd;
            }
            return start == trailer.mPayloadBytes ? std::string_view() : "its segments";
        }

        /// **The check of a file's segments**, the read's, over `file` whole, whose trailer `checkTrailer` passed: the
        /// check that failed, or nothing where its table holds and each segment's bytes hold their digest.
        std::string_view checkSegments(const EntryTrailer& trailer, std::span<const std::byte> file)
        {
            std::array<SegmentRecord, sSegmentsMost> records{};
            const std::span<SegmentRecord> table(records.data(), trailer.mSegments);
            std::memcpy(
                table.data(), file.data() + static_cast<std::size_t>(trailer.mPayloadBytes), table.size_bytes());
            if (const std::string_view failed = checkTable(trailer, table); !failed.empty())
                return failed;

            std::uint64_t start = 0;
            for (const SegmentRecord& record : table)
            {
                if (digestOf(
                        file.subspan(static_cast<std::size_t>(start), static_cast<std::size_t>(record.mEnd - start)))
                    != record.mDigest)
                    return "its digest";
                start = record.mEnd;
            }
            return {};
        }

        /// What stands in the temporaries beside a write's own file: a retired folder, by its name's end.
        constexpr std::string_view sRetiredSuffix = ".retired";

        /// The number `name` is in decimal digits, as `std::to_string` writes it, after `prefix`: a version's
        /// folder, a format's after its "v", and a retired folder's before its suffix. Nothing for any other name.
        std::optional<std::uint32_t> numberOf(std::string_view name, const std::string_view prefix)
        {
            if (!name.starts_with(prefix))
                return std::nullopt;
            name.remove_prefix(prefix.size());
            std::uint32_t number = 0;
            const std::from_chars_result parsed = std::from_chars(name.data(), name.data() + name.size(), number);
            if (parsed.ec != std::errc() || parsed.ptr != name.data() + name.size() || std::to_string(number) != name)
                return std::nullopt;
            return number;
        }

        /// Whether `entry` is a folder and no link to one.
        bool isFolder(const std::filesystem::directory_entry& entry)
        {
            std::error_code failed;
            return entry.symlink_status(failed).type() == std::filesystem::file_type::directory && !failed;
        }

        /// Whether `entry` is a file and no link to one.
        bool isFile(const std::filesystem::directory_entry& entry)
        {
            std::error_code failed;
            return entry.symlink_status(failed).type() == std::filesystem::file_type::regular && !failed;
        }

        /// What a start found in the folder of the temporaries.
        struct Temporaries
        {
            /// Temporaries a killed process left, removed.
            std::uint64_t mStale = 0;

            /// The retired folders an earlier start left undeleted.
            std::vector<std::filesystem::path> mRetired;

            /// The number the next retired folder takes: past every one standing.
            std::uint32_t mNextRetired = 0;
        };

        /// The most version tables a marker holds, past any `Policy::mGenerationsKept`, and the most kinds a table
        /// states, past any owner's: a marker that states more of either is no marker.
        constexpr std::uint32_t sGenerationsMost = 16;
        constexpr std::uint32_t sKindsMost = 256;

        /// "RTXV": the marker's first word.
        constexpr std::uint32_t sMarkerMagic = 0x56585452u;

        /// What the marker is named, beside the kinds' folders.
        constexpr std::string_view sMarkerName = "versions";

        /// **The version tables the marker at `path` holds**, the newest build's first, each as `kinds` versions back
        /// to back; none where there is no marker or it does not hold: an untrusted file. **A marker of another
        /// count of kinds is read by the kinds the two share**, a kind it lacks at nought, so a build that has a
        /// kind more and the one before it keep each other's folders as two builds of one count do, where a marker
        /// read as none had each retire the other's at every switch.
        std::vector<std::uint32_t> readMarker(const std::filesystem::path& path, const std::uint32_t kinds)
        {
            Misc::ByteBuffer read;
            const std::size_t most = sizeof(std::uint32_t) * (3 + std::size_t{ sGenerationsMost } * sKindsMost);
            if (!Platform::readWhole(path, read, most).isOk() || read.size() < 3 * sizeof(std::uint32_t))
                return {};
            std::array<std::uint32_t, 3> head{};
            std::memcpy(head.data(), read.data(), sizeof(head));
            const std::size_t stated = head[1];
            const std::size_t tables = head[2];
            if (head[0] != sMarkerMagic || stated == 0 || stated > sKindsMost || tables > sGenerationsMost
                || read.size() != sizeof(head) + sizeof(std::uint32_t) * tables * stated)
                return {};
            std::vector<std::uint32_t> versions(tables * kinds);
            const std::size_t shared = std::min<std::size_t>(stated, kinds);
            for (std::size_t table = 0; table < tables; ++table)
                std::memcpy(versions.data() + table * kinds,
                    read.data() + sizeof(head) + sizeof(std::uint32_t) * table * stated,
                    sizeof(std::uint32_t) * shared);
            return versions;
        }

        /// The folders under `directory` of the versions that are their kind's in none of `kept`'s tables, `kinds`
        /// versions each: each kind's folder listed, a few names, and no entry opened.
        std::vector<std::filesystem::path> foldersNoBuildMakes(const std::filesystem::path& directory,
            const std::uint32_t kinds, const std::span<const std::uint32_t> kept)
        {
            std::vector<std::filesystem::path> folders;
            for (std::uint32_t kind = 0; kind < kinds; ++kind)
            {
                const std::optional<std::vector<std::filesystem::directory_entry>> versions
                    = Platform::listFolder(directory / std::to_string(kind));
                if (!versions.has_value())
                    continue;
                for (const std::filesystem::directory_entry& entry : *versions)
                {
                    const std::optional<std::uint32_t> version
                        = numberOf(Files::pathToUnicodeString(entry.path().filename()), {});
                    if (!version.has_value() || !isFolder(entry))
                        continue;
                    bool made = false;
                    for (std::size_t table = 0; table < kept.size() / kinds && !made; ++table)
                        made = kept[table * kinds + kind] == *version;
                    if (!made)
                        folders.push_back(entry.path());
                }
            }
            return folders;
        }

        /// **The layout before this one moved into this one's**, `older` into `directory`, by the first store made
        /// where this one has no marker: each kind's folder becomes the folder of the version this build states for
        /// the kind, one rename a kind whatever it holds and no entry opened, and the files beside the entries follow.
        /// **Under this build's versions, and not those the layout's own marker states**: that layout kept a kind's
        /// entries of every version in one folder, so no one version names what it holds, and the marker of a store
        /// a release before 26.12.0 filled, or one whose first start under 26.12.0 never ended its sweep, states no
        /// version at all. A key holds its entry's version, so what this build asks for is found where it asks, and
        /// what it asks for no more stands beside it unasked until the folder's version is retired. Whatever will
        /// not move, a kind its owner files no more among it, is left for the start to retire with what remains of
        /// `older`.
        void adoptOlderLayout(const std::filesystem::path& older, const std::filesystem::path& directory,
            const std::span<const std::uint32_t> versions)
        {
            // A start cut short before it wrote the marker finds this layout without one, and goes on.
            std::error_code failed;
            if (std::filesystem::exists(directory / sMarkerName, failed))
                return;

            for (std::size_t kind = 0; kind < versions.size(); ++kind)
            {
                const std::filesystem::directory_entry from(older / std::to_string(kind), failed);
                if (versions[kind] == 0 || !isFolder(from))
                    continue;
                const std::filesystem::path to = directory / std::to_string(kind) / std::to_string(versions[kind]);
                std::filesystem::create_directories(to.parent_path(), failed);
                std::filesystem::rename(from.path(), to, failed);
            }

            // A file beside the entries is its owner's to check as it reads it, as it is where it was written. The
            // marker stays: the builds it names filed in no folder of this layout.
            if (const std::optional<std::vector<std::filesystem::directory_entry>> beside = Platform::listFolder(older);
                beside.has_value())
                for (const std::filesystem::directory_entry& entry : *beside)
                {
                    const std::filesystem::path to = directory / entry.path().filename();
                    if (entry.path().filename() != sMarkerName && isFile(entry) && !std::filesystem::exists(to, failed))
                        std::filesystem::rename(entry.path(), to, failed);
                }
        }

        /// Removes every temporary under `folder` older than `Platform::sPartialStaleAfter`, and finds the retired
        /// folders standing there.
        Temporaries sweepTemporaries(const std::filesystem::path& folder)
        {
            Temporaries found;
            const std::optional<std::vector<std::filesystem::directory_entry>> listed = Platform::listFolder(folder);
            if (!listed.has_value())
                return found;
            const std::filesystem::file_time_type now = std::filesystem::file_time_type::clock::now();
            for (const std::filesystem::directory_entry& entry : *listed)
            {
                const std::string name = Files::pathToUnicodeString(entry.path().filename());
                if (name.ends_with(sRetiredSuffix) && isFolder(entry))
                {
                    found.mRetired.push_back(entry.path());
                    if (const std::optional<std::uint32_t> number
                        = numberOf(std::string_view(name).substr(0, name.size() - sRetiredSuffix.size()), {});
                        number.has_value() && *number < std::numeric_limits<std::uint32_t>::max())
                        found.mNextRetired = std::max(found.mNextRetired, *number + 1);
                }
                else
                    found.mStale += Platform::sweepStalePartial(entry, now) == Platform::Partial::Removed ? 1 : 0;
            }
            return found;
        }
    }

    Store::Store(const std::filesystem::path& directory, const Policy& policy)
        : mDirectory(directory / ("v" + std::to_string(sLayout)))
        , mTemporaries(mDirectory / "tmp")
        , mPolicy(policy)
    {
        assert(policy.mGenerationsKept >= 1 && policy.mGenerationsKept <= sGenerationsMost
            && "a store that keeps no build's entries, or more builds' than its marker holds");
        assert(!policy.mVersions.empty() && "a store of no kind");
        assert(policy.mVersions.size() <= sKindsMost && "more kinds than a marker states");
        std::error_code failed;
        std::filesystem::create_directories(mTemporaries, failed);
        if (failed)
            Log(Debug::Warning) << "The content store at " << Files::pathToUnicodeString(mDirectory)
                                << " could not be made, and will miss: " << failed.message();

        // **Before anything is read here, and not at the start**: a file beside the entries is read by its owner as
        // soon as the store is made, and an entry is asked for before the store's thread has run.
        adoptOlderLayout(directory / ("v" + std::to_string(sLayoutAdopted)), mDirectory, policy.mVersions);

        mMonitor.give([&] {
            mQueue.emplace_back(StartTask{});
            return true;
        });
        mWorker = Platform::startThread("content store", [this](const std::stop_token& stop) { serve(stop); });
    }

    Store::~Store()
    {
        flush();
        mWorker = std::jthread();
    }

    std::filesystem::path Store::pathIn(const Key& key, const std::uint32_t kind, const std::uint32_t version) const
    {
        const std::string name = std::format("{:016x}{:016x}", key.mHash[0], key.mHash[1]);
        return mDirectory / std::to_string(kind) / std::to_string(version) / name.substr(0, 2) / name;
    }

    std::filesystem::path Store::pathOf(const Key& key, const std::uint32_t kind) const
    {
        assert(kind < mPolicy.mVersions.size() && "a kind the store's owner does not have");
        assert(mPolicy.mVersions[kind] != 0 && "a kind its owner files no more, whose folders a start retires");
        return pathIn(key, kind, mPolicy.mVersions[kind]);
    }

    bool Store::adopt(const Key& key, const std::uint32_t kind, const std::filesystem::path& path)
    {
        // A store whose thread is gone has read no table, and takes nothing over.
        if (!mStarted.load(std::memory_order_acquire)
            && !mMonitor.await([&] { return mStarted.load(std::memory_order_relaxed); }))
            return false;

        const std::size_t kinds = mPolicy.mVersions.size();
        const std::uint32_t own = mPolicy.mVersions[kind];
        for (std::size_t table = 1; table < mKept.size() / kinds; ++table)
        {
            const std::uint32_t version = mKept[table * kinds + kind];
            if (version == 0 || version == own)
                continue;
            const std::filesystem::path from = pathIn(key, kind, version);
            if (!Platform::statOf(from).isOk())
                continue;

            // **Linked, so the build that left it reads it still**, and an A/B of the two makes it once; moved where
            // the volume links nothing, as exFAT does not, and that build then makes its own again.
            std::error_code failed;
            std::filesystem::create_directories(path.parent_path(), failed);
            std::filesystem::create_hard_link(from, path, failed);
            if (failed && failed != std::errc::file_exists)
                std::filesystem::rename(from, path, failed);
            if (!failed)
            {
                mMonitor.under([&] { ++mStats.mAdopted; });
                return true;
            }
            // Another thread or process took it over first, or it would not come.
            if (Platform::statOf(path).isOk())
                return true;
        }
        return false;
    }

    bool Store::read(const Key& key, const std::uint32_t kind, const std::uint32_t version, Misc::ByteBuffer& payload)
    {
        const Asked asked{ .mKey = key, .mKind = kind, .mVersion = version };
        const std::filesystem::path path = pathOf(key, kind);
        Whole whole = readFile(path, asked, payload);
        if (whole == Whole::Missing && adopt(key, kind, path))
            whole = readFile(path, asked, payload);
        const bool found = whole == Whole::Read;

        mMonitor.under([&] {
            ++(found ? mStats.mFound : mStats.mMissed);
            if (found)
                mStats.mReadBytes += payload.size();
        });
        return found;
    }

    std::optional<Opened> Store::open(const Key& key, const std::uint32_t kind, const std::uint32_t version)
    {
        // The file opened only where it stands: a miss is the common case at a content's first sessions, and opening
        // a missing file throws.
        Opened opened;
        opened.mPath = pathOf(key, kind);
        std::error_code missing;
        const bool found = (std::filesystem::is_regular_file(opened.mPath, missing) || adopt(key, kind, opened.mPath))
            && openFile(opened, Asked{ .mKey = key, .mKind = kind, .mVersion = version });

        mMonitor.under([&] { ++(found ? mStats.mFound : mStats.mMissed); });
        if (!found)
            return std::nullopt;
        return opened;
    }

    void Store::noteReadFailure(const std::filesystem::path& path, const std::error_code& failed)
    {
        // Said once, as a whole file that would not read is (`readFile`), and counted as the miss it is.
        if (!mReadFailureLogged.exchange(true, std::memory_order_relaxed))
            Log(Debug::Warning) << "The content store could not read " << Files::pathToUnicodeString(path)
                                << ", and counts every miss after it: " << failed.message();
    }

    bool Store::openFile(Opened& opened, const Asked& asked)
    {
        std::uint64_t fileBytes = 0;
        try
        {
            opened.mFile = Platform::File::open(opened.mPath);
            fileBytes = Platform::File::size(opened.mFile);
        }
        catch (const std::system_error& failed)
        {
            // Gone since it was found is the miss it reads as; any other failure leaves the entry unread every session.
            if (failed.code() != std::errc::no_such_file_or_directory)
                noteReadFailure(opened.mPath, failed.code());
            opened.mFile = Platform::File::ScopedHandle();
            return false;
        }

        EntryTrailer trailer{};
        std::string_view failed;
        std::error_code unread;
        Read read = readTail(opened.mFile, fileBytes, trailer, unread);
        if (read == Read::Short)
            failed = "its length";
        if (read == Read::Whole)
            failed = checkTrailer(trailer, asked, fileBytes);

        std::array<SegmentRecord, sSegmentsMost> records{};
        const std::span<SegmentRecord> table(records.data(), failed.empty() ? trailer.mSegments : 0);
        if (read == Read::Whole && failed.empty())
        {
            read = readAt(opened.mFile, trailer.mPayloadBytes, std::as_writable_bytes(table), unread);
            if (read == Read::Short)
                failed = "its length";
        }
        // **A read the system failed is a miss, and the file stays**: the fault is the disk's or the moment's, and an
        // entry deleted for it is one a play computes again for nothing.
        if (read == Read::Failed)
        {
            noteReadFailure(opened.mPath, unread);
            opened.mFile = Platform::File::ScopedHandle();
            return false;
        }
        if (failed.empty())
            failed = checkTable(trailer, table);
        if (!failed.empty())
        {
            opened.mFile = Platform::File::ScopedHandle();
            refuse(opened.mPath, failed);
            return false;
        }

        for (std::uint32_t at = 0; at < trailer.mSegments; ++at)
        {
            opened.mEnds[at] = records[at].mEnd;
            opened.mDigests[at] = records[at].mDigest;
        }
        opened.mSegments = trailer.mSegments;
        return true;
    }

    bool Store::readSegments(
        Opened& entry, const std::uint32_t first, const std::uint32_t count, const std::span<std::byte> into)
    {
        assert(count > 0 && "a read of no segment");
        assert(first + count <= entry.mSegments && "segments past the entry's");
        const std::uint64_t start = entry.startOf(first);
        assert(into.size() == entry.endOf(first + count - 1) - start && "a read into another length than its segments");

        std::error_code unread;
        const Read read = readAt(entry.mFile, start, into, unread);
        bool whole = read == Read::Whole;
        for (std::uint32_t at = first; whole && at < first + count; ++at)
            whole = digestOf(into.subspan(static_cast<std::size_t>(entry.startOf(at) - start),
                        static_cast<std::size_t>(entry.endOf(at) - entry.startOf(at))))
                == entry.mDigests[at];
        if (!whole)
        {
            if (read == Read::Failed)
                noteReadFailure(entry.mPath, unread);
            else
                refuse(entry.mPath, read == Read::Short ? "its length" : "its digest");
            entry.mFile = Platform::File::ScopedHandle();
        }
        else
            mMonitor.under([&] { mStats.mReadBytes += into.size(); });
        return whole;
    }

    bool Store::holds(const Key& key, const std::uint32_t kind)
    {
        const std::filesystem::path path = pathOf(key, kind);
        const bool found = entryStands(path) || (adopt(key, kind, path) && entryStands(path));
        mMonitor.under([&] { ++(found ? mStats.mHeld : mStats.mUnheld); });
        return found;
    }

    void Store::write(Filed entry)
    {
        assert(entry.mKind < mPolicy.mVersions.size() && "a kind the store's owner does not have");
        assert(entry.mVersion <= mPolicy.mVersions[entry.mKind]
            && "an entry of a version past its kind's, which goes up with every entry's");
        assert(entry.mPayload.size() <= sPayloadMost && "an entry past what a stored file may hold");
        assert(entry.mSegmentEnds.size() < sSegmentsMost && "an entry of more segments than a file may hold");
        assert(std::ranges::is_sorted(entry.mSegmentEnds) && "segments whose ends fall");
        assert((entry.mSegmentEnds.empty() || entry.mSegmentEnds.back() == entry.mPayload.size())
            && "segments that do not end where the payload does");

        // **In the queue at once, in the order it came, and the writer waits there for room**: what a waiting writer
        // holds is its own payload either way, so the queue past its bound holds no more than the writers held
        // beside it. A store that is stopping has no thread to make room, and the wait ends.
        const std::size_t most = mPolicy.mQueuedBytesMost;
        mMonitor.give([&] {
            mQueuedBytes += entry.mPayload.size();
            mQueue.emplace_back(std::move(entry));
            return true;
        });
        mMonitor.await([&] { return mQueuedBytes <= most; });
    }

    void Store::writeBeside(const std::string_view name, Misc::ByteBuffer bytes)
    {
        assert(!name.empty() && "a file beside the entries with no name");
        assert(
            name.find_first_of("/\\") == std::string_view::npos && "a file beside the entries, in no folder of them");
        mMonitor.give([&] {
            // **The later bytes are the file**: one of the name still waiting would be written and written over, so
            // it leaves the queue where it stands, and the file still lands after every entry handed before it.
            mStats.mSuperseded += std::erase_if(mQueue, [&](const Task& task) {
                const BesideTask* const waiting = std::get_if<BesideTask>(&task);
                return waiting != nullptr && waiting->mName == name;
            });
            mQueue.emplace_back(BesideTask{ .mName = std::string(name), .mBytes = std::move(bytes) });
            return true;
        });
    }

    void Store::discard(const Key& key, const std::uint32_t kind)
    {
        mMonitor.give([&] {
            mQueue.emplace_back(DiscardTask{ .mKey = key, .mKind = kind });
            return true;
        });
    }

    void Store::flush()
    {
        mMonitor.await([&] { return mQueue.empty() && mInFlight == 0; });
    }

    void Store::flushRetired()
    {
        mMonitor.await([&] { return mQueue.empty() && mInFlight == 0 && !mRetiring; });
    }

    std::size_t Store::flushFor(const std::chrono::milliseconds patience)
    {
        std::size_t left = 0;
        const Misc::Monitor::Awaited awaited = mMonitor.awaitFor(patience, [&] {
            left = mQueue.size() + static_cast<std::size_t>(mInFlight);
            return left == 0;
        });
        return awaited == Misc::Monitor::Awaited::StillWaiting ? left : 0;
    }

    Stats Store::getStats()
    {
        return mMonitor.under([&] { return mStats; });
    }

    void Store::serve(const std::stop_token& stop)
    {
        // **What was handed goes first, and a retired folder is deleted a turn at a time between**: a turn at one
        // is taken only from an empty queue, counted by no `flush`, and as short as `sRetiredMostATurn` files, so a
        // write waits behind one turn at the most and the store's going behind no more.
        Task task = StartTask{};
        bool handed = false;
        mMonitor.serve(
            stop, [&] { return !mQueue.empty() || mRetiring; },
            [&] {
                handed = !mQueue.empty();
                if (!handed)
                    return;
                task = std::move(mQueue.front());
                mQueue.pop_front();
                if (const Filed* const write = std::get_if<Filed>(&task))
                    mQueuedBytes -= write->mPayload.size();
                ++mInFlight;
            },
            [&](const std::stop_token&) {
                if (!handed)
                {
                    retireSome();
                    return;
                }
                run(task);
                // Let go of the payload, so an idle store holds no write's bytes.
                task = StartTask{};
                mMonitor.hand([&] { --mInFlight; });
            });
    }

    void Store::run(Task& task)
    {
        std::visit(
            [this]<class Kind>(Kind& one) {
                if constexpr (std::is_same_v<Kind, StartTask>)
                    start();
                else if constexpr (std::is_same_v<Kind, Filed>)
                    writeFile(one);
                else if constexpr (std::is_same_v<Kind, BesideTask>)
                {
                    const std::filesystem::path path = mDirectory / one.mName;
                    const Result<void, Platform::IoError> written
                        = Platform::writeWhole(path, std::array{ std::span<const std::byte>(one.mBytes) },
                            Platform::Durability::Whole, mTemporaries);
                    noteWritten(path, one.mBytes.size(), written.isOk() ? std::error_code{} : written.error().mCode);
                }
                else
                    refuse(pathOf(one.mKey, one.mKind), "a payload its owner could not read");
            },
            task);
    }

    void Store::start()
    {
        const auto kinds = static_cast<std::uint32_t>(mPolicy.mVersions.size());
        Temporaries found = sweepTemporaries(mTemporaries);

        // **A folder no build kept makes is retired by a rename into the temporaries**, one step whatever it holds,
        // and deleted behind the writes (`retireSome`). A rename the system refused leaves the folder where it is,
        // for the next start that looks.
        const auto retire = [&](const std::filesystem::path& folder) {
            std::filesystem::path to = mTemporaries / std::to_string(found.mNextRetired);
            to += sRetiredSuffix;
            std::error_code failed;
            std::filesystem::rename(folder, to, failed);
            if (failed)
                return false;
            ++found.mNextRetired;
            found.mRetired.push_back(std::move(to));
            return true;
        };

        // **An older layout's folder beside this one's is no build's that still starts here**, by the user's
        // decision, with whatever this one did not take over: looked for at every start, as no marker says a layout
        // was met. A newer layout's is left.
        if (const std::optional<std::vector<std::filesystem::directory_entry>> beside
            = Platform::listFolder(mDirectory.parent_path());
            beside.has_value())
            for (const std::filesystem::directory_entry& entry : *beside)
                if (const std::optional<std::uint32_t> layout
                    = numberOf(Files::pathToUnicodeString(entry.path().filename()), "v");
                    layout.has_value() && *layout < sLayout && isFolder(entry))
                    retire(entry.path());

        // **The folders of versions no build kept makes, retired once as a build the marker does not hold starts**:
        // the marker beside the kinds holds the last builds' version tables, the newest first; each kind's folder is
        // listed then, a few names and no entry opened, and none at a start after. A build the marker holds already
        // moves to its front and retires nothing, its entries and the others' standing side by side.
        const std::span<const std::uint32_t> now = mPolicy.mVersions;
        const std::filesystem::path marker = mDirectory / sMarkerName;
        const std::vector<std::uint32_t> held = readMarker(marker, kinds);
        const auto tableAt = [&](const std::size_t table) { return std::span(held).subspan(table * kinds, kinds); };
        std::optional<std::size_t> met;
        for (std::size_t table = 0; table < held.size() / kinds && !met.has_value(); ++table)
            if (std::ranges::equal(tableAt(table), now))
                met = table;

        // This build's table first, then the others the marker held, as many as are kept. **Said to every thread
        // that asks before anything is retired** (`adopt`): no folder a kept table states is among what follows.
        mKept.assign(now.begin(), now.end());
        for (std::size_t table = 0;
            table < held.size() / kinds && mKept.size() < std::size_t{ mPolicy.mGenerationsKept } * kinds; ++table)
            if (table != met)
                mKept.insert(mKept.end(), tableAt(table).begin(), tableAt(table).end());
        mMonitor.hand([&] { mStarted.store(true, std::memory_order_release); });

        if (mKept != held)
        {
            // A build the marker did not hold, or fewer kept than it held: some build's entries are no build's
            // now. The marker is written once every such folder is retired, so a start that could not retire
            // one looks again.
            bool retired = true;
            if (!met.has_value() || mKept.size() < held.size())
                for (const std::filesystem::path& folder : foldersNoBuildMakes(mDirectory, kinds, mKept))
                    retired = retire(folder) && retired;
            if (retired)
            {
                // Through the store's own folder of temporaries, as an entry is, which is the one folder swept for
                // what a killed process left.
                const std::array<std::uint32_t, 3> head{ sMarkerMagic, kinds,
                    static_cast<std::uint32_t>(mKept.size() / kinds) };
                const std::array<std::span<const std::byte>, 2> parts{ std::as_bytes(std::span(head)),
                    std::as_bytes(std::span<const std::uint32_t>(mKept)) };
                std::ignore = Platform::writeWhole(marker, parts, Platform::Durability::Whole, mTemporaries);
            }
        }

        mRetired = std::move(found.mRetired);
        mMonitor.under([&] {
            mStats.mStale += found.mStale;
            mRetiring = !mRetired.empty();
        });
    }

    void Store::retireSome()
    {
        assert(!mRetired.empty() && "a turn at a retired folder with none to delete");
        const Platform::RemovedSome removed = Platform::removeSome(mRetired.back(), sRetiredMostATurn);

        // **A folder that will not go is left where it stands**, for the next start to try: a turn that removed
        // nothing removes nothing the next time, and would be taken for ever.
        if (removed.mGone || removed.mFiles + removed.mFolders == 0)
            mRetired.pop_back();
        mMonitor.hand([&] {
            mStats.mOutdated += removed.mFiles;
            mRetiring = !mRetired.empty();
        });
    }

    Store::Whole Store::readFile(const std::filesystem::path& path, const Asked& asked, Misc::ByteBuffer& payload)
    {
        // **Bounded before it is read**: a file is untrusted, and one past the most a payload holds is
        // refused on its size, unread rather than allocated for.
        if (const Result<void, Platform::IoError> read
            = Platform::readWhole(path, payload, tailBytesOf(sSegmentsMost) + sPayloadMost);
            !read.isOk())
        {
            if (read.error().mFailure == Platform::IoFailure::NotFound)
                return Whole::Missing;
            if (read.error().mFailure == Platform::IoFailure::TooLarge)
                refuse(path, "its size");
            // The first failure of a read that is no missing file is said, and the rest counted: a folder the store
            // cannot read is a miss a player should hear of.
            else
                noteReadFailure(path, read.error().mCode);
            return Whole::Unread;
        }

        EntryTrailer trailer{};
        if (payload.size() < sizeof(trailer))
        {
            refuse(path, "its length");
            return Whole::Unread;
        }
        const std::size_t fileBytes = payload.size();
        std::memcpy(&trailer, payload.data() + fileBytes - sizeof(trailer), sizeof(trailer));
        std::string_view failed = checkTrailer(trailer, asked, fileBytes);
        if (failed.empty())
            failed = checkSegments(trailer, payload);
        if (!failed.empty())
        {
            refuse(path, failed);
            return Whole::Unread;
        }
        payload.resize(static_cast<std::size_t>(trailer.mPayloadBytes));
        return Whole::Read;
    }

    void Store::refuse(const std::filesystem::path& path, const std::string_view check)
    {
        // **What the delete answered is read**: a file that stays is refused again by the next read that reaches it,
        // and a delete the system failed is said once, beside the refusal.
        std::error_code failed;
        const bool deleted = std::filesystem::remove(path, failed);
        mMonitor.under([&] { ++mStats.mRefused; });
        if (!mRefusalLogged.exchange(true, std::memory_order_relaxed))
            Log(Debug::Warning) << "The content store refused " << Files::pathToUnicodeString(path) << " on " << check
                                << (deleted ? ", deleted it" : ", could not delete it: " + failed.message())
                                << ", and counts every refusal after it";
    }

    void Store::writeFile(const Filed& task)
    {
        const std::filesystem::path path = pathOf(task.mKey, task.mKind);
        std::error_code failed;

        // A key whose file stands is not written again: a key is its entry's whole input, so the file holds these
        // bytes. A file a fault left as long as a trailer is refused by the next read that reaches it, and the next
        // write makes it; a shorter one is written over here (`entryStands`).
        if (entryStands(path))
            return;

        std::filesystem::create_directories(path.parent_path(), failed);

        // One segment, the whole payload, where the entry states none.
        std::array<SegmentRecord, sSegmentsMost> records{};
        const std::span<const std::uint64_t> ends = task.mSegmentEnds;
        const std::uint64_t whole = task.mPayload.size();
        const auto segments = static_cast<std::uint32_t>(std::max<std::size_t>(ends.size(), 1));
        std::uint64_t start = 0;
        for (std::uint32_t at = 0; at < segments; ++at)
        {
            const std::uint64_t end = ends.empty() ? whole : ends[at];
            records[at] = SegmentRecord{ .mEnd = end,
                .mDigest = digestOf(std::span<const std::byte>(task.mPayload)
                        .subspan(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start))) };
            start = end;
        }
        const std::span<const SegmentRecord> table(records.data(), segments);

        const EntryTrailer trailer{ .mMagic = sMagic,
            .mFormat = sEntryFormat,
            .mKind = task.mKind,
            .mVersion = task.mVersion,
            .mKey = task.mKey.mHash,
            .mTableDigest = digestOf(std::as_bytes(table)),
            .mPayloadBytes = whole,
            .mSegments = segments,
            .mReserved = 0 };

        // **Written whole** (`Platform::writeWhole`), so a reader sees a whole entry or none, and two
        // writers of one key, which write the same bytes, leave one.
        const std::array<std::span<const std::byte>, 3> parts{ std::span<const std::byte>(task.mPayload),
            std::as_bytes(table), std::as_bytes(std::span(&trailer, 1)) };
        if (const Result<void, Platform::IoError> written
            = Platform::writeWhole(path, parts, Platform::Durability::Whole, mTemporaries);
            !written.isOk())
            failed = written.error().mCode;

        noteWritten(path, whole, failed);
    }

    void Store::noteWritten(const std::filesystem::path& path, const std::uint64_t bytes, const std::error_code& failed)
    {
        mMonitor.under([&] {
            ++(failed ? mStats.mDropped : mStats.mWritten);
            if (!failed)
                mStats.mWrittenBytes += bytes;
        });
        if (!failed)
            return;
        if (!mWriteFailureLogged)
            Log(Debug::Warning) << "The content store could not write " << Files::pathToUnicodeString(path)
                                << ", and counts every write that fails after it: " << failed.message();
        mWriteFailureLogged = true;
    }
}
