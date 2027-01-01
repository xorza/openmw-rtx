#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include <components/common/language/result.hpp>

namespace Disk {
class FileSystem;
}

namespace RtxTool {
/// Writes `bytes` as the whole of `path` (`Platform::writeWhole`): a report, a picture, a record a
/// later run reads. Where it cannot, the answer names the file and the system's reason, so a run
/// that wrote nothing fails and says where.
Result<void, std::string> writeReport(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    std::string_view bytes
);

/// Makes `folder` and what is missing above it, for a run to write into.
///
/// @throws std::runtime_error where it cannot be made.
void requireFolder(Disk::FileSystem& disk, const std::filesystem::path& folder);

/// Removes the file an earlier run left at `path`, so that it is not read as this run's.
///
/// @throws std::runtime_error where it will not go.
void requireGone(Disk::FileSystem& disk, const std::filesystem::path& path);
} // namespace RtxTool
