#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <components/esm/refid.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/vfs/pathutil.hpp>

namespace Disk {
class FileSystem;
}

namespace ESM {
struct ESM_Context;
struct Static;
struct Cell;
} // namespace ESM

namespace Loading {
class Listener;
}

namespace Files {
class Collections;
}

namespace MWWorld {
template <class T>
class Store;

class GroundcoverStore {
private:
    std::map<ESM::RefId, VFS::Path::Normalized> mMeshCache;
    std::map<std::pair<std::int32_t, std::int32_t>, std::vector<ESM::ESM_Context>> mCellContexts;
    ToUTF8::FromType mEncoding = ToUTF8::WINDOWS_1252;

public:
    void init(
        Disk::FileSystem& disk,
        const Store<ESM::Static>& statics,
        const Files::Collections& fileCollections,
        const std::vector<std::string>& groundcoverFiles,
        ToUTF8::FromType encoding,
        Loading::Listener* listener
    );

    VFS::Path::NormalizedView getGroundcoverModel(ESM::RefId id) const {
        auto it = mMeshCache.find(id);
        if (it == mMeshCache.end()) {
            return {};
        }
        return it->second;
    }

    void initCell(ESM::Cell& cell, std::int32_t cellX, std::int32_t cellY) const;

    /// What a reader of a cell's files decodes names by, or they match no record here.
    ToUTF8::FromType getEncoding() const { return mEncoding; }
};
} // namespace MWWorld
