#include "vfsstamp.hpp"

#include <span>
#include <string>
#include <system_error>

#include <components/common/language/result.hpp>
#include <components/platform/filestat.hpp>
#include <components/vfs/file.hpp>
#include <components/vfs/manager.hpp>

namespace ContentStore {
std::optional<VfsStamp> stampOf(const VFS::Manager& vfs, const VFS::Path::NormalizedView path) {
    const Result<VFS::FileStat, std::error_code> stat = vfs.getStat(path);
    if (!stat.isOk()) {
        return std::nullopt;
    }
    const std::string archive = vfs.getArchive(VFS::Path::Normalized(path));
    const Platform::FileStat& file = stat.value().mFile;
    Digest digest("stamp", 2);
    digest.add(std::span<const char>(archive));
    digest.add(file.mSize);
    digest.add(file.mModified.time_since_epoch().count());
    digest.add(file.mChanged.count());
    digest.add(stat.value().mEntryOffset);
    digest.add(stat.value().mEntrySize);
    return VfsStamp{ .mKey = digest.getKey(), .mModified = file.mModified };
}
} // namespace ContentStore
