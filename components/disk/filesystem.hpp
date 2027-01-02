#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/common/language/result.hpp>
#include <components/platform/appendfile.hpp>
#include <components/platform/filestat.hpp>
#include <components/platform/folder.hpp>
#include <components/platform/wholefile.hpp>

#include "entry.hpp"
#include "file.hpp"
#include "filefigures.hpp"
#include "filetable.hpp"

namespace Common {
class Stretch;
}

namespace Disk {
/// **The one way to a file** (`docs/architecture.md`, "Files"): `main` makes it and hands it down, and whoever holds it
/// may reach the disk. Any thread may call it. It counts what each file came to, and notes each call to the calling
/// thread's vitals (`docs/vitals.md`). A question about a name alone, as the current folder or the temporary one, stays
/// the standard's.
class FileSystem {
public:
    FileSystem() = default;

    /// Every `File` it opened is gone.
    ~FileSystem() = default;

    /// Pinned, as its holders keep a reference.
    FileSystem(const FileSystem&) = delete;
    FileSystem& operator=(const FileSystem&) = delete;

    Result<File, std::error_code> open(const std::filesystem::path& path);

    /// Closed where the system refused.
    Platform::AppendFile openToAppend(const std::filesystem::path& path, Platform::AppendStart start);

    /// `Platform::readWhole`, `most` the most bytes the file may hold.
    Result<void, Platform::IoError> readWhole(const std::filesystem::path& path, ByteBuffer& into, std::size_t most);
    Result<void, Platform::IoError> readWhole(const std::filesystem::path& path, std::string& into, std::size_t most);

    /// A whole text with its lines ended by `\n` alone, whichever system wrote it.
    Result<std::string, Platform::IoError> readText(const std::filesystem::path& path);

    /// `Platform::writeWhole`: a reader finds the old file or the new one, never a part.
    Result<void, Platform::IoError> writeWhole(
        const std::filesystem::path& path,
        std::span<const std::span<const std::byte>> parts,
        Platform::Durability durability
    );

    /// With its temporary in `temporaries`, on the target's volume.
    Result<void, Platform::IoError> writeWhole(
        const std::filesystem::path& path,
        std::span<const std::span<const std::byte>> parts,
        Platform::Durability durability,
        const std::filesystem::path& temporaries
    );

    Result<void, Platform::IoError> writeWhole(
        const std::filesystem::path& path,
        std::span<const std::byte> bytes,
        Platform::Durability durability
    );
    Result<void, Platform::IoError> writeWhole(
        const std::filesystem::path& path,
        std::string_view text,
        Platform::Durability durability
    );

    /// A file's size and times, a link's those of what it leads to.
    Result<Platform::FileStat, std::error_code> stat(const std::filesystem::path& path);

    Entry entryAt(const std::filesystem::path& path);

    bool exists(const std::filesystem::path& path) { return entryAt(path).mKind != Entry::Kind::None; }

    /// Every entry of `folder`, in no order, listed whole before the caller acts on any.
    Result<std::vector<Entry>, std::error_code> list(const std::filesystem::path& folder);

    /// `folder` and every folder above it that is missing.
    Result<void, std::error_code> makeFolders(const std::filesystem::path& folder);

    Result<void, std::error_code> rename(const std::filesystem::path& from, const std::filesystem::path& to);

    /// A second name for the file `from`, on one volume.
    Result<void, std::error_code> link(const std::filesystem::path& from, const std::filesystem::path& to);

    /// A file, a link or an empty folder, and whether one stood there.
    Result<bool, std::error_code> remove(const std::filesystem::path& path);

    /// `folder` with everything in it, a link removed and not followed. Nothing there is no failure.
    Result<void, std::error_code> removeTree(const std::filesystem::path& folder);

    /// One bounded step of a folder's removal (`Platform::removeSome`).
    Platform::RemovedSome removeSome(const std::filesystem::path& folder, std::uint32_t most);

    /// Removes `path` where it is a temporary a killed process left (`Platform::sweepStalePartial`).
    Platform::Partial sweepStalePartial(const std::filesystem::path& path, std::filesystem::file_time_type now);

    /// What every file it met came to, and all of them. A file's row is its index, which never changes.
    DiskFigures read(std::vector<FileFigures>& into) const { return mFiles.read(into); }

    const std::filesystem::path& pathOf(const std::size_t row) const { return mFiles.pathOf(row); }

private:
    Result<void, std::error_code> answer(const std::filesystem::path& path, const std::error_code& failed);
    Result<void, Platform::IoError> readInto(
        const std::filesystem::path& path,
        const Result<void, Platform::IoError>& read,
        std::size_t bytes,
        Common::Stretch& call
    );
    Result<void, Platform::IoError> wrote(
        const std::filesystem::path& path,
        const Result<void, Platform::IoError>& written,
        std::span<const std::span<const std::byte>> parts,
        Common::Stretch& call
    );

    FileTable mFiles;
};
} // namespace Disk
