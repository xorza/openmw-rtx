#pragma once

#include <cctype>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <components/common/text/algorithm.hpp>

namespace Disk {
class FileSystem;
}

namespace Files {
using PathContainer = std::vector<std::filesystem::path>;

/// \brief File collection across several directories
///
/// This class lists all files with one specific extensions within one or more
/// directories. If the same file appears more than once, the file in the directory
/// with the higher priority is used.
class MultiDirCollection {
public:
    using TContainer = std::map<std::string, std::filesystem::path, CiComp>;
    using TIter = TContainer::const_iterator;

private:
    TContainer mFiles;

public:
    MultiDirCollection(Disk::FileSystem& disk, const Files::PathContainer& directories, std::string_view extension);
    ///< Directories are listed with increasing priority.
    /// \param extension The extension that should be listed in this collection. Must
    /// contain the leading dot.

    std::filesystem::path getPath(std::string_view file) const;
    ///< Return full path (including filename) of \a file.
    ///
    /// If the file does not exist, an exception is thrown. \a file must include
    /// the extension.

    bool doesExist(std::string_view file) const;
    ///< \return Does a file with the given name exist?

    TIter begin() const;
    ///< Return iterator pointing to the first file.

    TIter end() const;
    ///< Return iterator pointing past the last file.
};
} // namespace Files
