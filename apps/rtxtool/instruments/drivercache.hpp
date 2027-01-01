#pragma once

#include <filesystem>
#include <string_view>

#include <components/common/hash/digestwords.hpp>

namespace Disk {
class FileSystem;
}

namespace RtxTool {
/// Where the driver keeps its compiled code of one set of shaders: a directory of its own in the
/// harness's folder, and only the current one.
///
/// Of its own, because the driver otherwise shares one cache with every program and prunes it at a size
/// limit, so another program's shaders evict these. In the harness's folder (`RtxTool::harnessDirectory`)
/// so it goes with the build that made them. One per set of shaders, named by the digest of the
/// modules the renderer reads, because the driver never drops an entry: a directory kept across a
/// build's shader edits grew past a gigabyte. A changed set is a new directory, and `sweep` removes the
/// old one.
///
/// Nothing here settles which code the driver runs, and nothing has to: the driver builds a launch's code
/// again from its own profile and swaps it in at a frame of some processes, and the build pins every
/// shader's float arithmetic (`RtxVulkan::pinModule`) so both codes trace the same frame.
class DriverCache {
public:
    /// The cache of the set of shaders called `name`, whose digest is `shaders`, in `harness`, its
    /// directory made where there is none.
    DriverCache(
        Disk::FileSystem& disk,
        const std::filesystem::path& harness,
        std::string_view name,
        const DigestWords& shaders
    );

    const std::filesystem::path& getDirectory() const { return mDirectory; }

    /// Points the driver at the directory, through the variables the NVIDIA driver and Mesa's drivers
    /// read, with a size far past what one set of these shaders takes, so the driver prunes nothing.
    /// Before anything makes a device, because the driver reads them once.
    void applyToDriver() const;

    /// Removes every other cache beside the same shaders: modules that are no longer there.
    /// Where one will not go — another process still reads it — it stays for the next.
    void sweep() const;

private:
    Disk::FileSystem& mDisk;
    std::filesystem::path mRoot;
    std::filesystem::path mDirectory;
};
} // namespace RtxTool
