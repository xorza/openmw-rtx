#pragma once

#include <components/rtx/prepare/filestamps.hpp>
#include <components/vfs/pathutil.hpp>

namespace VFS {
class Manager;
}

namespace MWRender {
/// A file's stamp as the virtual file system holds it (`ContentStore::stampOf`).
class VfsStamps final : public Rtx::FileStamps {
public:
    explicit VfsStamps(const VFS::Manager& vfs)
        : mVfs(vfs) {}

    std::optional<Rtx::FileStamp> stampOf(VFS::Path::NormalizedView path) override;

private:
    const VFS::Manager& mVfs;
};
} // namespace MWRender
