#include "reportfile.hpp"

#include <stdexcept>
#include <system_error>

#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/wholefile.hpp>

namespace RtxTool {
Result<void, std::string> writeReport(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const std::string_view bytes
) {
    const Result<void, Platform::IoError> written = disk.writeWhole(path, bytes, Platform::Durability::Whole);
    if (!written.isOk()) {
        return Err{ "could not write " + Files::pathToUnicodeString(path) + ": " + written.error().mCode.message() };
    }
    return {};
}

void requireFolder(Disk::FileSystem& disk, const std::filesystem::path& folder) {
    if (const Result<void, std::error_code> made = disk.makeFolders(folder); !made.isOk()) {
        throw std::runtime_error(
            "the folder " + Files::pathToUnicodeString(folder) + " could not be made: " + made.error().message()
        );
    }
}

void requireGone(Disk::FileSystem& disk, const std::filesystem::path& path) {
    if (const Result<bool, std::error_code> removed = disk.remove(path); !removed.isOk()) {
        throw std::runtime_error(
            Files::pathToUnicodeString(path) + " of an earlier run could not be removed: " + removed.error().message()
        );
    }
}
} // namespace RtxTool
