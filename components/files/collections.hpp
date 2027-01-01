#pragma once

#include <filesystem>
#include <optional>

#include "multidircollection.hpp"

namespace Disk {
class FileSystem;
}

namespace Files {
class Collections {
public:
    /// Directories are listed with increasing priority.
    explicit Collections(Disk::FileSystem& disk, Files::PathContainer directories = {});

    ///< Return a file collection for the given extension.
    const MultiDirCollection& getCollection(std::string_view extension) const;

    std::filesystem::path getPath(std::string_view file) const;
    ///< Return full path (including filename) of \a file.
    ///
    /// If the file does not exist in any of the collection's
    /// directories, an exception is thrown. \a file must include the
    /// extension.

    bool doesExist(std::string_view file) const;
    ///< \return Does a file with the given name exist?

    const Files::PathContainer& getPaths() const;

private:
    std::optional<std::filesystem::path> find(std::string_view file) const;

    /// Never null, and a pointer so that a collection is assigned over.
    Disk::FileSystem* mDisk;

    Files::PathContainer mDirectories;

    mutable std::map<std::string, MultiDirCollection, CiComp> mCollections;
};
} // namespace Files
