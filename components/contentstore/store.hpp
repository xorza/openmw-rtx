#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include <components/misc/bytebuffer.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/monitor.hpp>
#include <components/platform/file.hpp>
#include <components/platform/thread.hpp>

#include "key.hpp"

namespace ContentStore
{
    /// What an owner files in a store, stated once as it opens it: the kinds its entries are, `[0, mKindCount)`, a
    /// file of another being refused.
    struct Policy
    {
        std::uint32_t mKindCount{};

        /// **Each kind's version its owner makes now**, by kind, or none for an owner whose entries never outlive a
        /// version: the entries of a version none of the last builds makes (`mGenerationsKept`) are ones no ask
        /// reaches again, their folder retired by the first start of a build the marker beside the kinds does not
        /// hold (`Stats::mOutdated`). An owner that states them files and asks every entry at its kind's.
        std::span<const std::uint32_t> mVersions{};

        /// **How many builds' versions stand side by side**: the marker holds the version tables of the last that
        /// many builds to start on the store, the newest first, and a start retires a version's folder only where
        /// the version is its kind's in none of them. Two, so an A/B of two trees, whose keys hold their versions
        /// already, retires nothing at either's start, where one table had each build delete the other's entries at
        /// every switch.
        std::uint32_t mGenerationsKept = 2;

        /// The most bytes of payload the queue holds, past which a writer waits (`Store::write`). Tens of megabytes
        /// against the largest entry an owner makes, so a burst of misses at a cell's arrival queues whole.
        std::size_t mQueuedBytesMost = std::size_t{ 64 } << 20;
    };

    /// What a store did since it was made, for a report and a test.
    struct Stats
    {
        /// Entries read whole, or opened, from their files, and the bytes of payload read out of them: an entry's
        /// whole, and each run of segments of an opened one.
        std::uint64_t mFound = 0;
        std::uint64_t mReadBytes = 0;

        /// Asks no entry answered: no file, or one this refused.
        std::uint64_t mMissed = 0;

        /// Entries `holds` found standing, and asks it found none for: apart from the reads, as it reads
        /// no payload.
        std::uint64_t mHeld = 0;
        std::uint64_t mUnheld = 0;

        /// Files refused and deleted: a wrong trailer, length or digest, or a payload its owner could not
        /// read (`discard`).
        std::uint64_t mRefused = 0;

        /// Files written, the entries and those handed to stand beside them, with the bytes of their payloads, and
        /// writes dropped because the write failed.
        std::uint64_t mWritten = 0;
        std::uint64_t mWrittenBytes = 0;
        std::uint64_t mDropped = 0;

        /// Files handed to stand beside the entries that a later one of the same name took the place of in the
        /// queue, unwritten (`Store::writeBeside`).
        std::uint64_t mSuperseded = 0;

        /// Temporary files the start's sweep removed that a killed process left.
        std::uint64_t mStale = 0;

        /// Files deleted so far with a folder a start retired: the entries of a version no build kept makes
        /// (`Policy::mVersions`), and what an older format's folder held.
        std::uint64_t mOutdated = 0;

        bool operator==(const Stats&) const = default;

        /// What the store did between `earlier` and this reading, a later one of the same store.
        constexpr Stats since(const Stats& earlier) const
        {
            return Stats{ .mFound = mFound - earlier.mFound,
                .mReadBytes = mReadBytes - earlier.mReadBytes,
                .mMissed = mMissed - earlier.mMissed,
                .mHeld = mHeld - earlier.mHeld,
                .mUnheld = mUnheld - earlier.mUnheld,
                .mRefused = mRefused - earlier.mRefused,
                .mWritten = mWritten - earlier.mWritten,
                .mWrittenBytes = mWrittenBytes - earlier.mWrittenBytes,
                .mDropped = mDropped - earlier.mDropped,
                .mSuperseded = mSuperseded - earlier.mSuperseded,
                .mStale = mStale - earlier.mStale,
                .mOutdated = mOutdated - earlier.mOutdated };
        }
    };

    /// An entry `write` files: its key, its kind and its version, its payload, and where the payload's segments end,
    /// each kept with a digest of its own, so a range of them reads and checks alone, as KTX 2 indexes its levels: a
    /// made chain's levels. No end for one segment, the whole payload.
    struct Filed
    {
        Key mKey;
        std::uint32_t mKind = 0;
        std::uint32_t mVersion = 0;
        Misc::ByteBuffer mPayload;

        /// Each segment's end, rising, the last the payload's length.
        std::vector<std::uint64_t> mSegmentEnds;
    };

    /// The most segments an entry holds: a chain's levels to a texel at the largest side a slot holds, and the form's
    /// byte, with room past them. A trailer that states more is refused unread.
    inline constexpr std::uint32_t sSegmentsMost = 64;

    /// An entry opened for its segments to be read alone (`Store::readSegments`): its table and its file. Moved, never
    /// copied.
    class Opened
    {
    public:
        std::uint32_t getSegmentCount() const { return mSegments; }

        /// Where segment `segment` starts and ends in the payload; the payload's length is the last's end.
        std::uint64_t startOf(std::uint32_t segment) const { return segment == 0 ? 0 : mEnds[segment - 1]; }
        std::uint64_t endOf(std::uint32_t segment) const { return mEnds[segment]; }

    private:
        friend class Store;

        std::filesystem::path mPath;
        Platform::File::ScopedHandle mFile;
        std::uint32_t mSegments = 0;
        std::array<std::uint64_t, sSegmentsMost> mEnds{};
        std::array<Misc::DigestWords, sSegmentsMost> mDigests{};
    };

    /// What is derived from the content, kept on disk across sessions: one file per entry under its key, in a folder
    /// of its kind, a folder of its version under it, and 256 folders under that named by the key's first byte, as
    /// ccache and Bazel's disk cache keep theirs (`docs/architecture.md`, "One file an entry, and every entry
    /// untrusted"). **What a build makes no more is a folder by its name**, a version's or an older format's, which
    /// a start finds by listing a few names, opening no entry, and retires by a rename; the store's thread deletes it
    /// a few files a turn whenever nothing waits to be written (`docs/architecture.md`, "An entry's file stands in
    /// its version's folder"). Every file is untrusted data: its own trailer states its kind, its version, its key,
    /// its payload's length and its segments' table, each segment with its digest, and a file that does not match is
    /// a miss and is deleted. No cap, by the user's decision: an entry stays until its file is refused or deleted by
    /// hand, or its version or its format is one its owner makes no more.
    /// **Nothing held in memory**: what a frame needs of the content its owner keeps where it is used, as a geometry
    /// keeps its fold (`Rtx::ModelFold`) and a header its facts, so every ask reaches the disk and none comes from the
    /// frame's thread. Nothing here fails loudly: a directory that cannot be made or written is a store that misses.
    ///
    /// One for an owner's folder in a process, shared by every thread that asks it. Reads run on the asking thread;
    /// writes, the start's sweep and the deleting of what it retired run on a thread of the store's own, the writes
    /// behind a queue bounded in bytes. Pinned: the thread reaches every member.
    class Store
    {
    public:
        /// The longest payload a file may say it holds before it is refused unread: past any owner's
        /// entry, so a trailer a fault wrote cannot ask for gigabytes.
        static constexpr std::uint64_t sPayloadMost = std::uint64_t{ 1 } << 30;

        /// The file format's version, in every trailer, and **the folder of the store's that holds its
        /// files** (`v4`): two builds of different formats on one machine keep apart, and neither reads the other's
        /// entries as files to refuse. A start retires the folder of every older format beside its own, by the
        /// user's decision, and never a newer one's.
        static constexpr std::uint32_t sFormat = 4;

        /// The most files and emptied folders one turn of the store's thread deletes of a retired folder: what a
        /// write handed meanwhile, or the store's going, waits for at the most.
        static constexpr std::uint32_t sRetiredMostATurn = 64;

        /// @param directory where the store stands, made if it is not there and the store's own: its files are in
        ///        the folder of its format under it, and every folder there named as an older format's is retired.
        Store(const std::filesystem::path& directory, const Policy& policy);

        /// Finishes every write handed so far, then stops its thread: what is left of a retired folder stays where
        /// it was moved to, for the next start to go on with.
        ~Store();

        Store(const Store&) = delete;
        Store& operator=(const Store&) = delete;

        /// The entry `key` filed as `kind` at `version`, into `payload`, answering whether a whole one was there. A
        /// refused file is deleted.
        bool read(const Key& key, std::uint32_t kind, std::uint32_t version, Misc::ByteBuffer& payload);

        /// The entry `key` filed as `kind` at `version`, opened for its segments to be read alone, its payload unread:
        /// nothing where none stands, its trailer or its table does not hold, which refuses and deletes the file, or it
        /// names another kind or version. A hit, as a read is.
        std::optional<Opened> open(const Key& key, std::uint32_t kind, std::uint32_t version);

        /// Reads `count` segments of `entry` from `first` into `into`, as long as they are, each checked against its
        /// digest: false where the file is shorter than its segments or a digest does not hold, which refuses and
        /// deletes it, and where the system failed the read, which leaves it; `into` is then unspecified.
        bool readSegments(Opened& entry, std::uint32_t first, std::uint32_t count, std::span<std::byte> into);

        /// Whether an entry stands under `key` as a file of `kind` at `version`, by one `stat` and nothing opened:
        /// what a preparation asks of every entry a manifest names at every start, which needs the entry stored and
        /// not its bytes. A file a fault cut short or changed is found by the read that reaches it, which refuses
        /// and deletes it.
        bool holds(const Key& key, std::uint32_t kind, std::uint32_t version);

        /// Files `entry` on the store's thread, **in the order it came**: it joins the queue at once, and its writer
        /// waits there while the queue holds more than `Policy::mQueuedBytesMost`, as no writer is the frame's thread.
        /// A payload past the bound waits for none behind it: admitted only into an empty queue, it was passed by
        /// every smaller write for as long as they came.
        void write(Filed entry);

        /// Files `bytes` whole as the file `name` beside the entries (`getDirectory`), on the store's thread and in its
        /// turn among the entries' writes: a file of records of them (`Rtx::StampedRecords`) lands after every entry
        /// handed before it. Its caller never waits, as a loader on the frame's thread may be one, and its bytes are
        /// no part of the queue's bound: **one file of a name waits at the most**, a later one taking the place of
        /// one still in the queue (`Stats::mSuperseded`), so the queue holds a file a name however long its thread
        /// is held. A write that failed is logged and counted as an entry's is.
        void writeBeside(std::string_view name, Misc::ByteBuffer bytes);

        /// Deletes the entry `key` filed as `kind` at `version`, whose payload its owner could not read, on the
        /// store's thread: a write of the entry made again in its place finds no file and writes it.
        void discard(const Key& key, std::uint32_t kind, std::uint32_t version);

        /// Waits until every write and the start's sweep handed so far are done. **Never for what the start
        /// retired**, which is deleted behind every write and waited for by nothing in play.
        void flush();

        /// `flush` for `patience` at most, answering how many of them are still to do, nought once none is or none
        /// can be done: what a start waits out under its loading screen.
        std::size_t flushFor(std::chrono::milliseconds patience);

        /// `flush`, and then until every folder a start retired is deleted or will not go: a test's wait.
        void flushRetired();

        /// The folder the store's files are in: its format's under the directory it was made at.
        const std::filesystem::path& getDirectory() const { return mDirectory; }

        Stats getStats();

        /// Where the entry `key` of `kind` at `version` stands.
        std::filesystem::path pathOf(const Key& key, std::uint32_t kind, std::uint32_t version) const;

    private:
        /// What the store's thread is handed: the start's sweep, an entry to write, a file to write beside them, or
        /// a file to refuse.
        struct StartTask
        {
        };

        struct BesideTask
        {
            std::string mName;
            Misc::ByteBuffer mBytes;
        };

        struct DiscardTask
        {
            Key mKey;
            std::uint32_t mKind = 0;
            std::uint32_t mVersion = 0;
        };

        using Task = std::variant<StartTask, Filed, BesideTask, DiscardTask>;

        void serve(const std::stop_token& stop);
        void run(Task& task);

        /// The start's work: the sweep of stale temporaries, and the retiring of the folders no build kept makes, an
        /// older format's and a version's, each by a rename into the temporaries.
        void start();

        /// One turn at the last retired folder, taken where nothing was handed: `sRetiredMostATurn` of its files
        /// at the most.
        void retireSome();
        void writeFile(const Filed& task);

        /// Counts a write of `bytes` that ended, and says so the first time one `failed`.
        void noteWritten(const std::filesystem::path& path, std::uint64_t bytes, const std::error_code& failed);

        /// Says once a session that `path` would not read, `failed` the system's word: a miss after it is counted.
        void noteReadFailure(const std::filesystem::path& path, const std::error_code& failed);

        /// Opens `opened`'s file, which stands, for `key` filed as `kind` at `version`, and reads its trailer and its
        /// table; refuses and deletes it where either does not hold. A file the system will not open or read is a
        /// miss, and stays.
        bool openFile(Opened& opened, const Key& key, std::uint32_t kind, std::uint32_t version);

        /// Reads the file at `path` for `key` into `kind`, `version` and `payload`, answering whether
        /// it was whole; refuses and deletes it where it was not. Nothing where there is no file.
        bool readFile(const std::filesystem::path& path, const Key& key, std::uint32_t& kind, std::uint32_t& version,
            Misc::ByteBuffer& payload);

        /// Deletes the file at `path`, which failed `check`, and says so once a session.
        void refuse(const std::filesystem::path& path, std::string_view check);

        const std::filesystem::path mDirectory;

        /// Where every write's temporary stands, and every retired folder until it is deleted: one folder the start
        /// sweeps.
        const std::filesystem::path mTemporaries;
        const Policy mPolicy;

        /// What the store's thread and every asking thread share, under `mMonitor`.
        Misc::Monitor mMonitor;
        std::deque<Task> mQueue;
        std::size_t mQueuedBytes = 0;
        std::int32_t mInFlight = 0;
        Stats mStats;

        /// Whether `mRetired` holds a folder, as the store's thread last left it.
        bool mRetiring = false;

        /// The retired folders still to delete, the last the one in hand: what a start found in the temporaries and
        /// what it moved there, so no more than the folders a start lists. The store's thread alone.
        std::vector<std::filesystem::path> mRetired;

        /// Whether a failed write was logged: the first is, and the rest are counted (`mDropped`), as a
        /// full disk fails every write after it. The store's thread alone.
        bool mWriteFailureLogged = false;

        /// Whether a refused file, or a read that failed other than for its size, was logged: the first
        /// of each is, and the rest counted (`mRefused`, `mMissed`). Any thread, so atomic.
        std::atomic<bool> mRefusalLogged{ false };
        std::atomic<bool> mReadFailureLogged{ false };

        /// Last, so the thread is joined before the members it reads go.
        std::jthread mWorker;
    };
}
