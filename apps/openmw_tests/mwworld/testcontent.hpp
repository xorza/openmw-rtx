#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <apps/openmw/mwworld/esmloader.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <components/esm/gameformat.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/vfs/manager.hpp>

namespace MWWorld::Testing {
/// The content files of a test, read one after another as the game reads them.
class TestContent {
public:
    ESM::ReadersCache mReaders;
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
    EsmLoader mLoader{ mStore, mReaders, mVFS, nullptr, mFormats };
};
} // namespace MWWorld::Testing
