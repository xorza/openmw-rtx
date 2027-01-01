#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/contentstore/key.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/platform/wholefile.hpp>

namespace Disk {
class FileSystem;
}

/// Tiles of a content taken out of it for a bench to build, so that it builds what the game does. The game links none
/// of it.
namespace Nav {
/// One ground, and the sizes that have a tile on it.
struct CorpusTile {
    TileGeometry mGeometry;
    std::vector<AgentVoxels> mSizes;
};

enum class CorpusError : std::uint8_t {
    /// No file is there, or the system failed the read.
    Unreadable,

    /// It is no corpus, or one of another build's form.
    Unknown,

    /// It was cut short or changed.
    Damaged,
};

/// Whether the ground `key` is one of the one in `every` that a corpus takes: the same ones each time, and a kind of
/// ground as often as the content has it.
bool isInCorpus(const ContentStore::Key& key, std::uint32_t every);

Result<void, Platform::IoError> writeCorpus(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    std::span<const CorpusTile> tiles
);

Result<std::vector<CorpusTile>, CorpusError> readCorpus(Disk::FileSystem& disk, const std::filesystem::path& path);
} // namespace Nav
