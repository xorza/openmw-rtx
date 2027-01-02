#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <system_error>

#include <components/common/language/result.hpp>
#include <components/platform/file.hpp>

#include "filetable.hpp"

namespace Disk {
/// **A file open to be read by position, by any number of threads at once**, and closed as it goes. Move-only, and made
/// by a `FileSystem` alone.
class File {
public:
    /// Reads `into`'s length at `offset`: fewer bytes only at the file's end (`Platform::File::readAt`).
    Result<std::size_t, std::error_code> readAt(std::uint64_t offset, std::span<std::byte> into) const noexcept;

    Result<std::uint64_t, std::error_code> size() const noexcept;

private:
    friend class FileSystem;

    struct Leaving {
        void operator()(FileTable* files) const { files->countClosed(); }
    };

    /// Counted open from here to its end.
    File(Platform::File::ScopedHandle handle, FileTable& files, FileTable::Row& row);

    /// What this counts into, `mFiles` also as what is told once it closes.
    std::unique_ptr<FileTable, Leaving> mFiles;
    FileTable::Row* mRow;
    Platform::File::ScopedHandle mHandle;
};
} // namespace Disk
