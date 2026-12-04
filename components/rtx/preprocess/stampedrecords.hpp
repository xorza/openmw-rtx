#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <components/misc/bytebuffer.hpp>

#include "contentcodec.hpp"

namespace ContentStore
{
    class Store;
}

namespace Rtx
{
    /// How many records a key holds, its least recently named dropped past them: one for each install a desk switches
    /// between, the three a desk measures on and one more.
    inline constexpr std::size_t sRecordsPerKeyMost = 4;

    /// How many days a record stands that no run named: past them its content is gone.
    inline constexpr std::uint32_t sRecordUnnamedDaysMost = 30;

    /// **What a session learned of the content, by a key and a stamp**, so a session whose files stand as they did
    /// reads none of them again: a key's records, one for each stamp it was met at, each with the day a run last named
    /// it. The one mechanism under the source index (`SourceIndex`) and the preparation's manifest
    /// (`PreparationManifest`), which once kept two, each with an aging rule and an eviction of its own.
    ///
    /// **A key holds `sRecordsPerKeyMost` records, the least recently named dropped past them**, the earliest filed
    /// of those named one day; a record no run named for `sRecordUnnamedDaysMost` days goes (`dropUnnamed`). No lock:
    /// its owner's.
    template <class Payload>
    class StampedRecords
    {
    public:
        struct Record
        {
            std::uint64_t mStamp = 0;

            /// The day a run last named it, in days since the epoch.
            std::uint32_t mDay = 0;
            Payload mPayload{};
        };

    private:
        /// A map a `std::string_view` finds an entry of with no string made.
        struct NameHash
        {
            using is_transparent = void;
            std::size_t operator()(std::string_view name) const { return std::hash<std::string_view>{}(name); }
        };

        using ByKey = std::unordered_map<std::string, std::vector<Record>, NameHash, std::equal_to<>>;

    public:
        using const_iterator = typename ByKey::const_iterator;

        /// Every key with its records, in no order.
        const_iterator begin() const { return mByKey.begin(); }
        const_iterator end() const { return mByKey.end(); }

        /// How many records it holds, over every key.
        std::size_t size() const { return mCount; }

        /// `key`'s records, the earliest filed first; none where it has none.
        std::span<const Record> of(const std::string_view key) const
        {
            const auto found = mByKey.find(key);
            return found != mByKey.end() ? std::span<const Record>(found->second) : std::span<const Record>();
        }

        /// `key`'s record at `stamp`, marked named on `day`, a change once a day; null where it has none.
        const Payload* name(const std::string_view key, const std::uint64_t stamp, const std::uint32_t day)
        {
            const auto found = mByKey.find(key);
            if (found == mByKey.end())
                return nullptr;
            const auto record = std::ranges::find(found->second, stamp, &Record::mStamp);
            if (record == found->second.end())
                return nullptr;
            mChanged = mChanged || record->mDay != day;
            record->mDay = day;
            return &record->mPayload;
        }

        /// Files `payload` under `key` at `stamp`, named on `day`: in place of the record of that stamp where `key`
        /// has one, and after its others, the least recently named dropped past `sRecordsPerKeyMost`.
        void file(const std::string_view key, const std::uint64_t stamp, Payload payload, const std::uint32_t day)
        {
            auto found = mByKey.find(key);
            if (found == mByKey.end())
                found = mByKey.try_emplace(std::string(key)).first;
            std::vector<Record>& records = found->second;
            mCount -= std::erase_if(records, [&](const Record& record) { return record.mStamp == stamp; });
            if (records.size() >= sRecordsPerKeyMost)
            {
                records.erase(std::ranges::min_element(records, {}, &Record::mDay));
                --mCount;
            }
            records.push_back(Record{ .mStamp = stamp, .mDay = day, .mPayload = std::move(payload) });
            ++mCount;
            mChanged = true;
        }

        /// Drops every record no run named in the `sRecordUnnamedDaysMost` days before `day`.
        void dropUnnamed(const std::uint32_t day)
        {
            for (auto at = mByKey.begin(); at != mByKey.end();)
            {
                const std::size_t dropped = std::erase_if(at->second, [&](const Record& record) {
                    return day > record.mDay && day - record.mDay > sRecordUnnamedDaysMost;
                });
                mCount -= dropped;
                mChanged = mChanged || dropped > 0;
                at = at->second.empty() ? mByKey.erase(at) : std::next(at);
            }
        }

        /// Whether a record was filed, named on another day or dropped since the records were read or last written:
        /// what a write waits on.
        bool isChanged() const { return mChanged; }

        /// The records stand as a file its owner just laid (`encode`).
        void markWritten() { mChanged = false; }

        /// Appends every key and its records to `into`: the count of keys, then each key as `putKey` writes it, the
        /// count of its records in a byte, and each record's stamp, its day and its payload as `putPayload` writes
        /// it.
        template <class PutKey, class PutPayload>
            requires std::invocable<PutKey&, Misc::ByteBuffer&, std::string_view>
            && std::invocable<PutPayload&, Misc::ByteBuffer&, const Payload&>
        void encode(Misc::ByteBuffer& into, PutKey putKey, PutPayload putPayload) const
        {
            ContentBytes::put(into, static_cast<std::uint32_t>(mByKey.size()));
            for (const auto& [key, records] : mByKey)
            {
                putKey(into, std::string_view(key));
                ContentBytes::put(into, static_cast<std::uint8_t>(records.size()));
                for (const Record& record : records)
                {
                    ContentBytes::put(into, record.mStamp);
                    ContentBytes::put(into, record.mDay);
                    putPayload(into, record.mPayload);
                }
            }
        }

        /// Reads what `encode` wrote off the front of `from`, each key as `takeKey` reads it and each payload as
        /// `takePayload` does, both answering whether `from` held one. Nothing where it holds no such thing: **the
        /// file is untrusted**, so a count is no larger than the bytes left could hold, a key holds a record at least
        /// and `sRecordsPerKeyMost` at most, each of a stamp of its own, and no key stands twice, as no `file` leaves
        /// them.
        template <class TakeKey, class TakePayload>
            requires std::predicate<TakeKey&, std::span<const std::byte>&, std::string&>
            && std::predicate<TakePayload&, std::span<const std::byte>&, Payload&>
        static std::optional<StampedRecords> decode(
            std::span<const std::byte>& from, TakeKey takeKey, TakePayload takePayload)
        {
            // A key's count of records and one record's stamp and day: the least a key takes, whatever its name's
            // and its payload's own bytes.
            constexpr std::size_t keyBytesLeast = sizeof(std::uint8_t) + sizeof(std::uint64_t) + sizeof(std::uint32_t);
            std::uint32_t keys = 0;
            if (!ContentBytes::take(from, keys) || keys > from.size() / keyBytesLeast)
                return std::nullopt;

            StampedRecords read;
            read.mByKey.reserve(keys);
            std::string key;
            for (std::uint32_t at = 0; at < keys; ++at)
            {
                std::uint8_t count = 0;
                if (!takeKey(from, key) || !ContentBytes::take(from, count) || count == 0 || count > sRecordsPerKeyMost)
                    return std::nullopt;
                const auto [filed, added] = read.mByKey.try_emplace(key);
                if (!added)
                    return std::nullopt;
                std::vector<Record>& records = filed->second;
                records.reserve(count);
                for (std::uint8_t record = 0; record < count; ++record)
                {
                    Record one;
                    if (!ContentBytes::take(from, one.mStamp) || !ContentBytes::take(from, one.mDay)
                        || !takePayload(from, one.mPayload)
                        || std::ranges::find(records, one.mStamp, &Record::mStamp) != records.end())
                        return std::nullopt;
                    records.push_back(std::move(one));
                }
                read.mCount += count;
            }
            return read;
        }

    private:
        ByKey mByKey;
        std::size_t mCount = 0;
        bool mChanged = false;
    };

    /// What tells one owner's file of records from every other file, and one layout of it from the next.
    struct RecordFileKind
    {
        std::uint32_t mMagic = 0;
        std::uint32_t mFormat = 0;

        /// What its digest is made under.
        std::string_view mName;
    };

    /// **A file of records' envelope**: its kind's magic and format and the signature of what made its records, then
    /// its body, then a digest of everything before it in its last sixteen bytes. Read whole and written whole; a
    /// file of another kind, format or signature, one whose digest does not hold and one that does not read are each
    /// no file, so its owner starts from no record and never from half of them.
    namespace RecordFile
    {
        /// The most bytes a file of records is read at: a file is untrusted, and a large content list's stand near
        /// twenty megabytes.
        inline constexpr std::size_t sBytesMost = std::size_t{ 256 } << 20;

        /// Starts a file in `into`, which its body is appended to.
        void begin(Misc::ByteBuffer& into, const RecordFileKind& kind, std::uint64_t signature);

        /// Ends the file `begin` started in `into`, its body appended, with its digest.
        void seal(Misc::ByteBuffer& into, const RecordFileKind& kind);

        /// The body of `file`, a whole file's bytes, where it is `kind`'s under `signature` and its digest holds.
        std::optional<std::span<const std::byte>> bodyOf(
            std::span<const std::byte> file, const RecordFileKind& kind, std::uint64_t signature);

        /// Reads the file at `path` into `bytes` and answers its body there (`bodyOf`), or nothing where it does not
        /// read or is no such file.
        std::optional<std::span<const std::byte>> read(const std::filesystem::path& path, const RecordFileKind& kind,
            std::uint64_t signature, Misc::ByteBuffer& bytes);
    }

    /// **A file of records is written as its session goes** (`docs/architecture.md`, "The source index and the manifest
    /// are one mechanism, and written as the session goes"): whole, on the store's thread
    /// (`ContentStore::Store::writeBeside`), by whichever thread filed into it once an interval passed since the last,
    /// so a crash, a kill or a quit under the loading screen loses what the last interval learned and not the
    /// session's. Asked from any thread.
    class RecordWrites
    {
    public:
        /// How long after one write the next waits: what a killed session loses at most, against a file of
        /// megabytes laid and written whole each time.
        static constexpr std::chrono::seconds sEvery{ 30 };

        /// @param name the file's name beside the store's entries.
        /// @param started when its session started, which the first write waits an interval from: the records a
        ///        start files in its first seconds are not worth a file of every record before them.
        RecordWrites(ContentStore::Store& store, std::string_view name, std::chrono::steady_clock::time_point started,
            std::chrono::steady_clock::duration every = sEvery);

        /// Whether a write is due at `now`: answered true to one caller an interval, who then hands the file.
        bool claim(std::chrono::steady_clock::time_point now);

        /// Hands the store `bytes`, the whole file.
        void hand(Misc::ByteBuffer bytes);

    private:
        ContentStore::Store& mStore;
        const std::string mName;
        const std::chrono::steady_clock::duration mEvery;

        /// When the next write is due, on the steady clock.
        std::atomic<std::chrono::steady_clock::rep> mDue;
    };
}
