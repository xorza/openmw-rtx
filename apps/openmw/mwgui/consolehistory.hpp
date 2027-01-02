#pragma once

#include <cstddef>
#include <filesystem>
#include <list>
#include <string>

#include <components/platform/appendfile.hpp>

namespace Disk {
class FileSystem;
}

namespace MWGui {
/// The commands a person gave the console, as its file keeps them from one session to the next.
struct ConsoleHistory {
    /// What earlier sessions were told, the oldest first.
    std::list<std::string> mCommands;

    /// Takes this session's commands, a line each. Closed where the file could not be read.
    Platform::AppendFile mFile;
};

/// Reads the last `most` commands of `file` and cuts it down to them. One that stands and cannot be read is left as it
/// is.
ConsoleHistory openConsoleHistory(Disk::FileSystem& disk, const std::filesystem::path& file, std::size_t most);
} // namespace MWGui
