#pragma once

#include <string>
#include <vector>

#include <components/esm3/esmreader.hpp>

namespace Disk {
class FileSystem;
}

namespace ToUTF8 {
class Utf8Encoder;
}

namespace Files {
class Collections;
}

namespace Loading {
class Listener;
}

namespace EsmLoader {
struct EsmData;

inline constexpr std::size_t fileProgress = 1000;

struct Query {
    bool mLoadActivators = false;
    bool mLoadCells = false;
    bool mLoadContainers = false;
    bool mLoadDoors = false;
    bool mLoadGameSettings = false;
    bool mLoadLands = false;
    bool mLoadStatics = false;
};

EsmData loadEsmData(
    Disk::FileSystem& disk,
    const Query& query,
    const std::vector<std::string>& contentFiles,
    const Files::Collections& fileCollections,
    ESM::ReadersCache& readers,
    ToUTF8::Utf8Encoder* encoder,
    Loading::Listener* listener = nullptr
);
} // namespace EsmLoader
