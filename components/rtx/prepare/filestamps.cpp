#include "filestamps.hpp"

#include <bit>
#include <limits>

namespace Rtx
{
    KeptStamps::Shard& KeptStamps::shardOf(const std::string_view name)
    {
        // By the hash's highest bits, where a table takes its bucket by the lowest.
        static_assert(std::has_single_bit(sShardCount));
        return mShards[NameHash{}(name) >> (std::numeric_limits<std::size_t>::digits - std::countr_zero(sShardCount))];
    }

    std::optional<FileStamp> KeptStamps::stampOf(const VFS::Path::NormalizedView path)
    {
        const std::string_view name = path.value();
        Shard& shard = shardOf(name);
        {
            const std::scoped_lock lock(shard.mMutex);
            if (const auto kept = shard.mKept.find(name); kept != shard.mKept.end())
                return kept->second;
        }

        // Asked outside the lock, so the threads stamp side by side; two that ask one path at once both ask it, and
        // both answer the stamp kept, which the file may have moved from between them.
        const std::optional<FileStamp> stamp = mSource.stampOf(path);
        const std::scoped_lock lock(shard.mMutex);
        return shard.mKept.emplace(name, stamp).first->second;
    }
}
