#pragma once

#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <utility>

#include "constrainedfilestreambuf.hpp"
#include "istreamptr.hpp"
#include "streamwithbuffer.hpp"

namespace Files {

/// A file stream constrained to a specific region in the file, specified by the 'start' and 'length' parameters.
using ConstrainedFileStream = StreamWithBuffer<ConstrainedFileStreamBuf>;

/// What a stream's length is where it runs to the file's end.
inline constexpr std::size_t sToTheEnd = std::numeric_limits<std::size_t>::max();

/// A stream over `length` bytes of a shared file from `start`, which reads alongside every other stream over it.
inline IStreamPtr openConstrainedFileStream(SharedFile file, std::size_t start = 0, std::size_t length = sToTheEnd) {
    if (length == sToTheEnd) {
        const Result<std::uint64_t, std::error_code> size = file->size();
        if (!size.isOk()) {
            throw std::system_error(size.error(), "Failed to ask the size of an open file");
        }
        length = static_cast<std::size_t>(size.value()) - start;
    }
    return std::make_unique<ConstrainedFileStream>(
        std::make_unique<ConstrainedFileStreamBuf>(std::move(file), start, length)
    );
}

/// The same over a file of its own.
inline IStreamPtr openConstrainedFileStream(
    Disk::FileSystem& disk,
    const std::filesystem::path& filename,
    std::size_t start = 0,
    std::size_t length = sToTheEnd
) {
    return openConstrainedFileStream(openSharedFile(disk, filename), start, length);
}
} // namespace Files
