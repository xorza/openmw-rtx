#include "collections.hpp"

#include <ranges>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>

#include "conversion.hpp"

namespace Files {
Collections::Collections(Disk::FileSystem& disk, Files::PathContainer directories)
    : mDisk(&disk)
    , mDirectories(std::move(directories)) {}

const MultiDirCollection& Collections::getCollection(std::string_view extension) const {
    auto iter = mCollections.find(extension);
    if (iter == mCollections.end()) {
        auto result = mCollections.emplace(extension, MultiDirCollection(*mDisk, mDirectories, extension));

        iter = result.first;
    }

    return iter->second;
}

std::optional<std::filesystem::path> Collections::find(std::string_view file) const {
    for (const std::filesystem::path& directory : std::views::reverse(mDirectories)) {
        const Result<std::vector<Disk::Entry>, std::error_code> entries = mDisk->list(directory);
        if (!entries.isOk()) {
            throw std::filesystem::filesystem_error("a data folder could not be listed", directory, entries.error());
        }
        for (const Disk::Entry& entry : entries.value()) {
            if (Common::ciEqual(file, Files::pathToUnicodeString(entry.mPath.filename()))) {
                return entry.mPath;
            }
        }
    }
    return std::nullopt;
}

std::filesystem::path Collections::getPath(std::string_view file) const {
    if (std::optional<std::filesystem::path> path = find(file)) {
        return *std::move(path);
    }
    throw std::runtime_error("file " + std::string(file) + " not found");
}

bool Collections::doesExist(std::string_view file) const {
    return find(file).has_value();
}

const Files::PathContainer& Collections::getPaths() const {
    return mDirectories;
}
} // namespace Files
