#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

#include <components/common/language/result.hpp>
#include <components/platform/file.hpp>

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

    explicit File(Platform::File::ScopedHandle handle);

    Platform::File::ScopedHandle mHandle;
};
} // namespace Disk
