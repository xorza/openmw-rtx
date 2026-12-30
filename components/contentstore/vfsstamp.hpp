#pragma once

#include <filesystem>
#include <optional>

#include <components/vfs/pathutil.hpp>

#include "key.hpp"

namespace VFS {
class Manager;
}

namespace ContentStore {
/// What tells a content file from the one that stood under its name before, with nothing of it read.
struct VfsStamp {
    /// Of the archive or folder that holds it and of the file's stat (`VFS::FileStat`), its size and both its times:
    /// a file a later folder shadows, an archive rebuilt, a loose file written and one replaced with its time kept
    /// each move it.
    Key mKey;

    /// When the file was last written.
    std::filesystem::file_time_type mModified{};
};

/// The stamp of the file at `path`, or nothing where none stands. Any thread's.
std::optional<VfsStamp> stampOf(const VFS::Manager& vfs, VFS::Path::NormalizedView path);
} // namespace ContentStore
