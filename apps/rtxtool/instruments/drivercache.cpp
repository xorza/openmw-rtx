#include "drivercache.hpp"

#include <cstdint>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

#include <components/common/hash/digestwords.hpp>
#include <components/common/language/result.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/process.hpp>

#include "reportfile.hpp"

namespace RtxTool {
namespace {
/// Far past what one set of these shaders takes, which is under a hundred megabytes: the
/// size the driver prunes a cache at. In bytes for NVIDIA's variable, and in gibibytes, the
/// unit Mesa's `MESA_SHADER_CACHE_MAX_SIZE` reads a bare `G` as, for Mesa's.
constexpr std::uint64_t sDriverCacheGibibytes = 8;
constexpr std::uint64_t sDriverCacheBytes = sDriverCacheGibibytes << 30;

/// Where a shader set's caches go: in the harness's folder, named after the set.
std::filesystem::path cacheRootOf(const std::filesystem::path& harness, const std::string_view name) {
    return harness / Files::pathFromUnicodeString(std::string(name) + "-driver-cache");
}
} // namespace

DriverCache::DriverCache(
    Disk::FileSystem& disk,
    const std::filesystem::path& harness,
    const std::string_view name,
    const DigestWords& shaders
)
    : mDisk(disk)
    , mRoot(cacheRootOf(harness, name))
    , mDirectory(mRoot / Common::spellHash(shaders)) {
    requireFolder(mDisk, mDirectory);
}

void DriverCache::applyToDriver() const {
    Platform::Process::setEnvironment("__GL_SHADER_DISK_CACHE", "1");
    Platform::Process::setEnvironmentPath("__GL_SHADER_DISK_CACHE_PATH", mDirectory);
    Platform::Process::setEnvironment("__GL_SHADER_DISK_CACHE_SIZE", std::to_string(sDriverCacheBytes).c_str());
    Platform::Process::setEnvironment("__GL_SHADER_DISK_CACHE_SKIP_CLEANUP", "1");

    // Mesa's, for RADV, ANV and NVK: its cache goes in a directory of its own name under this
    // one, so the two drivers' files never meet.
    Platform::Process::setEnvironment("MESA_SHADER_CACHE_DISABLE", "false");
    Platform::Process::setEnvironmentPath("MESA_SHADER_CACHE_DIR", mDirectory);
    Platform::Process::setEnvironment(
        "MESA_SHADER_CACHE_MAX_SIZE", (std::to_string(sDriverCacheGibibytes) + "G").c_str()
    );
}

void DriverCache::sweep() const {
    // Listed whole before anything is removed, because an iterator over a directory being
    // emptied may or may not visit what follows the removal.
    const Result<std::vector<Disk::Entry>, std::error_code> listed = mDisk.list(mRoot);
    if (!listed.isOk()) {
        return;
    }

    for (const Disk::Entry& entry : listed.value()) {
        if (entry.mPath != mDirectory) {
            std::ignore = mDisk.removeTree(entry.mPath);
        }
    }
}
} // namespace RtxTool
