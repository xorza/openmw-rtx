#include "vfsstamps.hpp"

#include <optional>
#include <span>
#include <string>
#include <system_error>

#include <components/contentstore/key.hpp>
#include <components/misc/result.hpp>
#include <components/platform/filestat.hpp>
#include <components/vfs/file.hpp>
#include <components/vfs/manager.hpp>

namespace MWRender
{
    std::optional<Rtx::FileStamp> VfsStamps::stampOf(const VFS::Path::NormalizedView path)
    {
        const Result<VFS::FileStat, std::error_code> stat = mVfs.getStat(path);
        if (!stat.isOk())
            return std::nullopt;
        const std::string archive = mVfs.getArchive(VFS::Path::Normalized(path));
        const Platform::FileStat& file = stat.value().mFile;
        ContentStore::Digest digest("stamp", 2);
        digest.add(std::span<const char>(archive));
        digest.add(file.mSize);
        digest.add(file.mModified.time_since_epoch().count());
        digest.add(file.mChanged.count());
        digest.add(stat.value().mEntryOffset);
        digest.add(stat.value().mEntrySize);
        return Rtx::FileStamp{ .mStamp = digest.getKey().mHash[0], .mModified = file.mModified };
    }
}
