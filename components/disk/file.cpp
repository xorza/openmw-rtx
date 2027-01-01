#include "file.hpp"

#include <utility>

namespace Disk {
File::File(Platform::File::ScopedHandle handle)
    : mHandle(std::move(handle)) {}

Result<std::size_t, std::error_code> File::readAt(
    const std::uint64_t offset,
    const std::span<std::byte> into
) const noexcept {
    return Platform::File::readAt(mHandle, offset, into.data(), into.size());
}

Result<std::uint64_t, std::error_code> File::size() const noexcept {
    return Platform::File::size(mHandle);
}
} // namespace Disk
