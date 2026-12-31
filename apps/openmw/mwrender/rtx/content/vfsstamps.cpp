#include "vfsstamps.hpp"

#include <optional>

#include <components/contentstore/vfsstamp.hpp>

namespace MWRender {
std::optional<ContentStore::VfsStamp> VfsStamps::stampOf(const VFS::Path::NormalizedView path) {
    return ContentStore::stampOf(mVfs, path);
}
} // namespace MWRender
