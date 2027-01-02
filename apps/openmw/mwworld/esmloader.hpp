#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "contentloader.hpp"

namespace Disk {
class FileSystem;
}

namespace ToUTF8 {
class Utf8Encoder;
}

namespace VFS {
class Manager;
}

namespace ESM {
class ReadersCache;
struct Dialogue;
enum class GameFormat;
} // namespace ESM

namespace MWWorld {

class ESMStore;

struct EsmLoader : public ContentLoader {
    EsmLoader(
        Disk::FileSystem& disk,
        MWWorld::ESMStore& store,
        ESM::ReadersCache& readers,
        const VFS::Manager& vfs,
        ToUTF8::Utf8Encoder* encoder,
        std::vector<ESM::GameFormat>& gameFormats
    );

    std::optional<std::int32_t> getMasterFileFormat() const { return mMasterFileFormat; }

    void load(const std::filesystem::path& filepath, std::int32_t& index, Loading::Listener* listener) override;

private:
    Disk::FileSystem& mDisk;
    ESM::ReadersCache& mReaders;
    MWWorld::ESMStore& mStore;
    const VFS::Manager& mVFS;
    ToUTF8::Utf8Encoder* mEncoder;
    ESM::Dialogue* mDialogue = nullptr;
    std::optional<std::int32_t> mMasterFileFormat;
    std::vector<ESM::GameFormat>& mGameFormats;
    std::map<std::string, std::int32_t> mNameToIndex;
};

} /* namespace MWWorld */
