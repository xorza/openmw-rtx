#include "contentfile.hpp"

#include <array>
#include <ios>

#include <components/esm/defs.hpp>
#include <components/esm/refid.hpp>

namespace TestingOpenMW {
ESM::CellRef makeContentReference(const std::uint32_t index, const std::string_view id, const std::int32_t master) {
    ESM::CellRef reference;
    reference.blank();
    reference.mRefNum = ESM::RefNum{ .mIndex = index, .mContentFile = master };
    reference.mRefID = ESM::RefId::stringRefId(id);
    return reference;
}

ContentCell makeRoom(const std::string& name, const std::vector<ContentReference>& references) {
    ESM::Cell cell;
    cell.blank();
    cell.mName = name;
    cell.mData.mFlags = ESM::Cell::Interior;
    return { .mCell = cell, .mReferences = references };
}

ContentCell makeOutdoors(const glm::ivec2& at, const std::vector<ContentReference>& references) {
    ESM::Cell cell;
    cell.blank();
    cell.mData.mFlags = ESM::Cell::HasWater;
    cell.mData.mX = at.x;
    cell.mData.mY = at.y;
    return { .mCell = cell, .mReferences = references };
}

ContentFile::ContentFile(
    const std::filesystem::path& path,
    const std::initializer_list<std::string_view> masters,
    const ESM::FormatVersion version
)
    : mStream(path, std::ios::binary) {
    mWriter.setVersion();
    mWriter.setFormatVersion(version);
    for (const std::string_view master : masters) {
        mWriter.addMaster(master, 0);
    }
    mWriter.save(mStream);
}

void ContentFile::add(const ContentCell& cell) {
    mWriter.startRecord(ESM::REC_CELL);
    cell.mCell.save(mWriter);
    for (const ContentReference& placed : cell.mReferences) {
        if (!placed.mMovedTo.empty()) {
            mWriter.writeHNT("MVRF", placed.mReference.mRefNum.toUint32());
            if (const auto* const outdoors = placed.mMovedTo.getIf<ESM::ESM3ExteriorCellRefId>()) {
                mWriter.writeHNT("CNDT", std::array{ outdoors->getX(), outdoors->getY() });
            } else {
                mWriter.writeHNCString("CNAM", placed.mMovedTo.getRefIdString());
            }
        }
        placed.mReference.save(mWriter, false, false, placed.mIsDeleted);
    }
    mWriter.endRecord(ESM::REC_CELL);
}
} // namespace TestingOpenMW
