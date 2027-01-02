#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <osg/Stats>
#include <osg/ref_ptr>

#include <apps/openmw/mwworld/esmloader.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/landmanager.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/gameformat.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/vfs/manager.hpp>

namespace MWWorld::Testing {
/// The content files of a test, read one after another as the game reads them.
class TestContent {
public:
    Disk::FileSystem mDisk;
    ESM::ReadersCache mReaders{ mDisk };
    ESMStore mStore;

    void read(const std::filesystem::path& file) {
        auto index = static_cast<std::int32_t>(mFormats.size());
        mFormats.emplace_back();
        mLoader.load(file, index, nullptr);
    }

    /// Once the last file is read, and what a test adds by hand is in the store.
    void finish() { mStore.setUp(); }

private:
    VFS::Manager mVFS;
    std::vector<ESM::GameFormat> mFormats;
    EsmLoader mLoader{ mDisk, mStore, mReaders, mVFS, nullptr, mFormats };
};

/// How often a land was looked for past the cache.
inline double countLoads(const LandManager& lands) {
    const osg::ref_ptr<osg::Stats> stats = new osg::Stats("lands", 1);
    lands.reportStats(stats->getLatestFrameNumber(), stats);
    double loads = -1;
    stats->getAttribute(stats->getLatestFrameNumber(), "Land Loaded", loads);
    return loads;
}
} // namespace MWWorld::Testing
