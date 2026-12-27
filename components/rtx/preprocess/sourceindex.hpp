#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string_view>

#include <components/misc/bytebuffer.hpp>
#include <components/resource/imageheader.hpp>
#include <components/rtx/preprocess/passkit/headerderived.hpp>
#include <components/rtx/preprocess/passkit/stampedrecords.hpp>

namespace Rtx
{
    /// What a source file came to where it was last read: the header's shape, and what was derived of its texels.
    struct SourceRecord
    {
        Resource::HeaderShape mShape;
        FileFacts mFacts;
    };

    /// **Every source texture's record, by its path and its stamp** (`StampedRecords`), so a session whose files
    /// stood as they were makes each header from its record with no read of its file
    /// (`Resource::HeaderDeriver::find`), as Git's index answers a file whose stat stands and ccache's direct mode
    /// trusts its manifest. Kept in one file beside the store, read whole at the start and laid whole as the session
    /// goes (`serialise`, `RecordWrites`); a file of another format or signature, or one that does not read whole,
    /// is an empty index.
    ///
    /// **A record is filed only of a file its stamp cannot hide a later write of** (`isSettled`): a record answers
    /// what the renderer shows of the file, where every other lookup is keyed by the bytes, so a stamp that lies is a
    /// wrong picture and not a miss.
    ///
    /// Asked and filed from every loader's thread at once, under its lock.
    class SourceIndex
    {
    public:
        /// **How long before it was stamped a file must have last been written for its stamp to stand for it**: a
        /// write that follows the stamp inside the time one tick of the file system's clock spans leaves the times,
        /// and so the stamp, as they were, as Git's racily clean entry does
        /// ([racy-git](https://git-scm.com/docs/racy-git)). Two seconds, the coarsest tick of a file system a content
        /// folder stands on, FAT's, where one of nanoseconds still moves only once a scheduler tick.
        static constexpr std::chrono::seconds sSettledAfter{ 2 };

        /// Whether a file last written at `modified` and stamped at `stamped`, both on the file clock, can no more
        /// be written under the stamp it has. Held against the stamping and not against the index's own file's
        /// time, as Git holds an entry: an index is written long after its session stamped a file, and a write a
        /// tick after the stamp then reads as older than the index. A file whose time is the future's, on a share
        /// whose clock runs ahead, is never settled.
        static constexpr bool isSettled(
            const std::filesystem::file_time_type modified, const std::filesystem::file_time_type stamped)
        {
            return stamped - modified >= sSettledAfter;
        }

        /// The index at `path`, read whole where it stands under this build's signature.
        explicit SourceIndex(const std::filesystem::path& path);

        SourceIndex(const SourceIndex&) = delete;
        SourceIndex& operator=(const SourceIndex&) = delete;
        ~SourceIndex() = default;

        /// `path`'s record at `stamp`, marked named on `day`; nothing where none is filed.
        std::optional<SourceRecord> find(std::string_view path, std::uint64_t stamp, std::uint32_t day);

        /// Files `record` under `path` at `stamp`, the stamp of a settled file, named on `day`.
        void file(std::string_view path, std::uint64_t stamp, const SourceRecord& record, std::uint32_t day);

        /// Drops every record no run named in the `sRecordUnnamedDaysMost` days before `day`.
        void dropUnnamed(std::uint32_t day);

        /// Whether a record was filed, named on another day or dropped since the index was read or last laid.
        bool isChanged() const;

        /// The index's file as its records stand, which then count as written. **Laid under the lock and written
        /// out of it, by its caller** (`RecordWrites`): a find waits out the laying, a pass over the records in
        /// memory, ten milliseconds or so for a large content list's hundred thousand, and never the disk.
        Misc::ByteBuffer serialise();

        std::size_t size() const;

    private:
        mutable std::mutex mMutex;
        StampedRecords<SourceRecord> mRecords;

        /// What the last file laid came to, which the next is reserved at.
        std::size_t mLaidBytes = 0;
    };
}
