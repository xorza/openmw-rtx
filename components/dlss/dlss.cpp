#include "dlss.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>

namespace DlssLibrary {
Folders foldersIn(const std::filesystem::path& userLocalData, const std::filesystem::path& game) {
    return Folders{ .mRuntime = userLocalData.empty() ? std::filesystem::path() : userLocalData / "dlss",
        .mGame = game };
}

bool installedIn(Disk::FileSystem& disk, const Folders& folders) {
    const auto holdsLibrary = [&](const std::filesystem::path& directory) {
        if (directory.empty()) {
            return false;
        }

        const Result<std::vector<Disk::Entry>, std::error_code> entries = disk.list(directory);
        return entries.isOk() && std::ranges::any_of(entries.value(), [](const Disk::Entry& entry) {
            return entry.mKind == Disk::Entry::Kind::File && isFeatureLibrary(entry.mPath.filename());
        });
    };
    return holdsLibrary(folders.mRuntime) || holdsLibrary(folders.mGame);
}
} // namespace DlssLibrary
