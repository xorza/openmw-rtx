#include "groundcoverstore.hpp"

#include <cstdint>

#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esmloader/esmdata.hpp>
#include <components/esmloader/load.hpp>
#include <components/resource/resourcehelpers.hpp>

#include "store.hpp"

namespace MWWorld {
void GroundcoverStore::init(
    Disk::FileSystem& disk,
    const Store<ESM::Static>& statics,
    const Files::Collections& fileCollections,
    const std::vector<std::string>& groundcoverFiles,
    const ToUTF8::FromType encoding,
    Loading::Listener* listener
) {
    ::EsmLoader::Query query;
    query.mLoadStatics = true;
    query.mLoadCells = true;

    mEncoding = encoding;
    ToUTF8::Utf8Encoder encoder(encoding);
    ESM::ReadersCache readers(disk);
    ::EsmLoader::EsmData content
        = ::EsmLoader::loadEsmData(disk, query, groundcoverFiles, fileCollections, readers, &encoder, listener);

    static constexpr std::string_view prefix = "grass/";
    for (const ESM::Static& stat : statics) {
        const VFS::Path::NormalizedView model = stat.mModel.getNormalized();
        if (!model.value().starts_with(prefix)) {
            continue;
        }
        mMeshCache[stat.mId] = Resource::correctMeshPath(model);
    }

    for (const ESM::Static& stat : content.mStatics) {
        const VFS::Path::NormalizedView model = stat.mModel.getNormalized();
        if (!model.value().starts_with(prefix)) {
            continue;
        }
        mMeshCache[stat.mId] = Resource::correctMeshPath(model);
    }

    for (ESM::Cell& cell : content.mCells) {
        if (!cell.isExterior()) {
            continue;
        }
        auto cellIndex = std::make_pair(cell.getGridX(), cell.getGridY());
        mCellContexts[cellIndex] = std::move(cell.mContextList);
    }
}

void GroundcoverStore::initCell(ESM::Cell& cell, std::int32_t cellX, std::int32_t cellY) const {
    cell.blank();

    auto searchCell = mCellContexts.find(std::make_pair(cellX, cellY));
    if (searchCell != mCellContexts.end()) {
        cell.mContextList = searchCell->second;
    }
}
} // namespace MWWorld
