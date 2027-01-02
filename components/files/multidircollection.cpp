#include "multidircollection.hpp"

#include <filesystem>

#include <components/common/language/result.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>

#include "conversion.hpp"

namespace Files {

MultiDirCollection::MultiDirCollection(
    Disk::FileSystem& disk,
    const Files::PathContainer& directories,
    std::string_view extension
) {
    for (const auto& directory : directories) {
        const Result<std::vector<Disk::Entry>, std::error_code> entries = disk.list(directory);
        if (!entries.isOk()) {
            Log(Debug::Info) << "Skipping invalid directory: " << directory;
            continue;
        }

        for (const Disk::Entry& entry : entries.value()) {
            const auto& path = entry.mPath;

            std::string ext = Files::pathToUnicodeString(path.extension());
            if (ext.size() != extension.size() + 1 || !Common::ciEndsWith(ext, extension)) {
                continue;
            }

            const auto filename = Files::pathToUnicodeString(path.filename());

            auto result = mFiles.find(filename);

            if (result == mFiles.end()) {
                mFiles.insert(std::make_pair(filename, path));
            } else if (result->first == filename) {
                mFiles[filename] = path;
            } else {
                // handle case folding
                mFiles.erase(result->first);
                mFiles.emplace(filename, path);
            }
        }
    }
}

std::filesystem::path MultiDirCollection::getPath(std::string_view file) const {
    auto iter = mFiles.find(file);

    if (iter == mFiles.end()) {
        throw std::runtime_error("file " + std::string(file) + " not found");
    }

    return iter->second;
}

bool MultiDirCollection::doesExist(std::string_view file) const {
    return mFiles.contains(file);
}

MultiDirCollection::TIter MultiDirCollection::begin() const {
    return mFiles.begin();
}

MultiDirCollection::TIter MultiDirCollection::end() const {
    return mFiles.end();
}
} // namespace Files
