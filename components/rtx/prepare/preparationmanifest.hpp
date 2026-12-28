#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/passkit/stampedrecords.hpp>

namespace Rtx
{
    class FileStamps;

    /// What the preparations read, model by model: the files each model's walk read and a digest of
    /// their stamps, so a start where a model's files stand as they were walks it no more, as ccache's
    /// direct mode trusts a file's stat for its manifest (`docs/architecture.md`, "The preparation
    /// is incremental by each file's stamp; the lookup is by content"). Kept in one file beside the
    /// store, read whole at the start and laid whole as the run goes (`serialise`, `RecordWrites`); a file of
    /// another format or signature, or one that does not read whole, is an empty manifest.
    ///
    /// **Every content list's models, each until no run named it for `sRecordUnnamedDaysMost` days**, so a
    /// switch between two profiles walks neither again. **A model's entries, one for each set of files it
    /// was walked from** (`StampedRecords`, the digest of their stamps an entry's stamp), as ccache's manifest
    /// does: two installs resolve one model to archives whose stamps differ, and one entry would be filed over by
    /// each start. Each name is held once, the files being indices into one table.
    ///
    /// **A model stands only where the store holds every entry its walk made or found**, as an action
    /// cache returns a result only where the blobs it names stand: an entry the store refused, or one
    /// deleted by hand, is the model walked again. A walk files the keys it asked the store for; what a
    /// thread answered from its own facts, or a chain another model claimed that run, is filed under the
    /// model that asked first. Each key held once, as the names are.
    ///
    /// No lock: its owner's, which lets every thread ask while none files (`ContentPreparation`).
    class PreparationManifest
    {
    public:
        /// One model's files and the digest of their stamps, as a walk hands them over.
        struct Entry
        {
            std::uint64_t mDigest = 0;
            std::vector<std::string> mFiles;

            /// The store's entries the walk made or found, each once, with the pass that filed it.
            std::vector<StoredKey> mKeys{};
        };

        PreparationManifest() = default;

        /// Moved and never copied: the index of the names views the names a deque holds, which a move
        /// keeps where they stand and a copy would leave the copy's index viewing the original's.
        PreparationManifest(const PreparationManifest&) = delete;
        PreparationManifest& operator=(const PreparationManifest&) = delete;
        PreparationManifest(PreparationManifest&&) noexcept = default;
        PreparationManifest& operator=(PreparationManifest&&) noexcept = default;
        ~PreparationManifest() = default;

        /// The manifest at `path`, made under `signature` — what the preparation computes and how, so
        /// a pass whose version moved walks every model again — or an empty one.
        static PreparationManifest read(const std::filesystem::path& path, std::uint64_t signature);

        /// The digest of `files`' stamps now, in their order.
        static std::uint64_t digestOf(std::span<const std::string> files, FileStamps& stamps);

        /// `model`'s entries as they were filed, by their digests, none where it has none.
        std::vector<Entry> entriesOf(std::string_view model) const;

        /// The digest of `model`'s entry whose files stand as they did when it was walked, and whose every
        /// entry its walk made `store` holds by its file (`ContentStore::holds`, one `stat` an entry). Nothing
        /// where no entry stands. Safe from any thread while nothing files an entry.
        std::optional<std::uint64_t> standingDigest(
            std::string_view model, FileStamps& stamps, ContentStore::Store& store) const;

        /// Files `entry` under `model`, named on `day`: in place of the entry of its digest where `model` has one, and
        /// after its others, the least recently named dropped past `sRecordsPerKeyMost`.
        void keep(std::string_view model, const Entry& entry, std::uint32_t day);

        /// Marks `model`'s entry of `digest`, which stood as it was walked, named on `day`: a change once a day.
        void name(std::string_view model, std::uint64_t digest, std::uint32_t day);

        /// Drops every entry no run named in the `sRecordUnnamedDaysMost` days before `day`.
        void dropUnnamed(std::uint32_t day);

        /// Whether an entry was filed, named on another day or dropped since it was read or last laid: what a write
        /// waits on.
        bool isChanged() const { return mEntries.isChanged(); }

        /// The manifest's file under `signature` as its entries stand, each name and key they use once, which then
        /// count as written.
        Misc::ByteBuffer serialise(std::uint64_t signature);

        std::size_t size() const { return mEntries.size(); }

    private:
        /// What an entry holds beside its digest and its day: its files' run in `mFiles` and its keys' run in
        /// `mKeyRuns`.
        struct Runs
        {
            std::uint32_t mFirst = 0;
            std::uint32_t mCount = 0;
            std::uint32_t mKeysFirst = 0;
            std::uint32_t mKeysCount = 0;
        };

        /// `name`'s index in the table, added where it is not there.
        std::uint32_t intern(std::string_view name);

        /// `key`'s index in the keys' table, added where it is not there.
        std::uint32_t internKey(const StoredKey& key);

        std::optional<std::uint32_t> indexOf(std::string_view name) const;

        /// The names, each once, in a deque so a name's characters stand where the index points.
        std::deque<std::string> mNames;
        std::unordered_map<std::string_view, std::uint32_t> mNameIndex;

        /// By the model's name, each of its own digest.
        StampedRecords<Runs> mEntries;

        /// Every entry's files, a run each, as indices into `mNames`: an entry filed over leaves its
        /// old run, which the next write leaves out, so the runs hold at most each run's twice.
        std::vector<std::uint32_t> mFiles;

        /// The keys, each once, and every entry's run of them as indices, as the names and the files.
        std::vector<StoredKey> mKeys;
        std::unordered_map<ContentStore::Key, std::uint32_t, ContentStore::KeyHash> mKeyIndex;
        std::vector<std::uint32_t> mKeyRuns;
    };
}
