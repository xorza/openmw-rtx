#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include <components/rtx/containers/namehash.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    /// A content file's stamp, and the time it was last written, which says whether the stamp can stand for the file
    /// (`SourceIndex::isSettled`).
    struct FileStamp
    {
        std::uint64_t mStamp = 0;
        std::filesystem::file_time_type mModified{};
    };

    /// What stands for a content file's version without reading it: the game's answers out of the
    /// virtual file system, the archive or folder that holds the file and its time (`ContentPreparation`).
    /// A stamp that moves is a file read again; one that lies costs a preparation it skipped, and
    /// never a wrong answer, since every lookup in the store is keyed by the bytes.
    class FileStamps
    {
    public:
        virtual ~FileStamps() = default;

        /// `path`'s stamp, or nothing where nothing stands at it. Safe from any thread.
        virtual std::optional<FileStamp> stampOf(VFS::Path::NormalizedView path) = 0;
    };

    /// Another's stamps, each path's asked of it once and kept: a preparation names a file under many
    /// models — half a million names for a hundred thousand files on a large content list — and a
    /// stamp of the game's is a lookup, an archive's name and a file time. Bounded by the files the
    /// content holds. Safe from any thread, and **kept in shards, each under a lock of its own**: half a million asks
    /// of one lock kept fifteen threads spinning on it for over half of a start where every model stands.
    class KeptStamps final : public FileStamps
    {
    public:
        explicit KeptStamps(FileStamps& source)
            : mSource(source)
        {
        }

        std::optional<FileStamp> stampOf(VFS::Path::NormalizedView path) override;

    private:
        /// The paths whose hash leads with the shard's index.
        struct Shard
        {
            std::mutex mMutex;
            std::unordered_map<std::string, std::optional<FileStamp>, NameHash, std::equal_to<>> mKept;
        };

        /// Several times the threads any machine prepares on, so two rarely ask one shard at once.
        static constexpr std::size_t sShardCount = 64;

        Shard& shardOf(std::string_view name);

        FileStamps& mSource;
        std::array<Shard, sShardCount> mShards;
    };
}
