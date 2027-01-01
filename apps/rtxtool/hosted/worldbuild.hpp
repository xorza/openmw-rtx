#pragma once

#include <cstdint>
#include <filesystem>

#include <apps/rtxtool/model/navbuild.hpp>
#include <apps/rtxtool/model/place.hpp>

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace RtxTool {
/// Builds the navigation mesh of one place in `every`, or of the cell at `only` where it names one, by the game's own
/// preparation with this thread asleep, into a store of its own in `folder`: made empty before, and gone after. The
/// world stands, and nothing else works.
NavBuild buildWorld(
    Threads::ThreadSystem& threads,
    Disk::FileSystem& disk,
    const CellAddress& only,
    std::uint32_t every,
    const std::filesystem::path& folder
);
} // namespace RtxTool
