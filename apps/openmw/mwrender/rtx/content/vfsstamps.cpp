#include "vfsstamps.hpp"

#include <optional>

#include <components/contentstore/vfsstamp.hpp>

namespace MWRender {
std::optional<Rtx::FileStamp> VfsStamps::stampOf(const VFS::Path::NormalizedView path) {
    const std::optional<ContentStore::VfsStamp> stamp = ContentStore::stampOf(mVfs, path);
    if (!stamp.has_value()) {
        return std::nullopt;
    }
    return Rtx::FileStamp{ .mStamp = stamp->mKey.mHash[0], .mModified = stamp->mModified };
}
} // namespace MWRender
