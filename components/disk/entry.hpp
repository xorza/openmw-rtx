#pragma once

#include <cstdint>
#include <filesystem>

namespace Disk {
/// What stands at a path, as it was when it was asked: a `std::filesystem::directory_entry` asks the disk again behind
/// its caller's back.
struct Entry {
    enum class Kind : std::uint8_t {
        /// Nothing stands there, or a link leads to nothing, or the system would not say.
        None,

        File,
        Folder,

        /// A device, a pipe or a socket.
        Other,
    };

    std::filesystem::path mPath;

    /// What it is, and for a link what the link leads to.
    Kind mKind = Kind::None;

    /// A symbolic link, or a junction on Windows.
    bool mIsLink = false;
};
} // namespace Disk
