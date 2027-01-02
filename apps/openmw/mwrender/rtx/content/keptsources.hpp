#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

#include <components/contentstore/stampedrecords.hpp>
#include <components/rtx/preprocess/sourceindex.hpp>

namespace Disk {
class FileSystem;
}

namespace ContentStore {
class Store;
}

namespace MWRender {
/// **The source index and its writes, for as long as its store stands** (`Rtx::SourceIndex`,
/// `ContentStore::RecordWrites`): made once, where each image manager handed over brings header sources of its own
/// (`HeaderSources`), so the index is read once a session and what one manager's loaders filed the next one finds, with
/// no file read back that the store's thread may not have written yet. Asked from every loader's thread at once.
class KeptSources {
public:
    /// The index's file's name beside the store's entries.
    static constexpr std::string_view sIndexName = "sources.index";

    /// @param disk what the index is read through.
    /// @param store the store the index stands beside, which outlives this.
    /// @param day the day this session names its records on, since the epoch (`ContentPipeline::getDay`).
    /// @param every how long after one write of the index the next waits.
    KeptSources(
        Disk::FileSystem& disk,
        ContentStore::Store& store,
        std::uint32_t day,
        std::chrono::steady_clock::duration every = ContentStore::RecordWrites::sEvery
    );

    KeptSources(const KeptSources&) = delete;
    KeptSources& operator=(const KeptSources&) = delete;

    /// Hands the store the index where anything moved, its records no run named for a month dropped: a session
    /// that ends names every record it will.
    ~KeptSources();

    /// `path`'s record at `stamp`, named today; nothing where none is filed.
    std::optional<Rtx::SourceRecord> find(std::string_view path, std::uint64_t stamp);

    /// Files `record` under `path` at `stamp`, the stamp of a settled file (`Rtx::SourceIndex::isSettled`), and
    /// hands the store the index where a write is due. **A find starts no write**: one that names a record on a
    /// new day is a change, and a walk through a known world would ask for a file of every record each half
    /// minute of its first day.
    void file(std::string_view path, std::uint64_t stamp, const Rtx::SourceRecord& record);

private:
    Rtx::SourceIndex mIndex;
    ContentStore::RecordWrites mWrites;

    const std::uint32_t mDay;
};
} // namespace MWRender
