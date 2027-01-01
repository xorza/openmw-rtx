#include "owncontent.hpp"

#include <chrono>
#include <cstdint>
#include <format>
#include <fstream>
#include <ios>
#include <string_view>
#include <system_error>

#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadclas.hpp>
#include <components/esm3/loadrace.hpp>
#include <components/esm3/loadstat.hpp>

namespace MWWorld {
namespace {
constexpr std::int32_t sSide = 8; // cells
constexpr std::uint32_t sReferences = 64; // in each

template <class Record>
void write(ESM::ESMWriter& writer, const std::string_view id) {
    Record record;
    record.blank();
    record.mId = ESM::RefId::stringRefId(id);
    writer.startRecord(Record::sRecordId);
    record.save(writer);
    writer.endRecord(Record::sRecordId);
}

void writeCell(ESM::ESMWriter& writer, const std::int32_t x, const std::int32_t y) {
    ESM::Cell cell;
    cell.blank();
    cell.mData.mX = x;
    cell.mData.mY = y;
    writer.startRecord(ESM::Cell::sRecordId);
    cell.save(writer);
    for (std::uint32_t i = 0; i < sReferences; ++i) {
        ESM::CellRef reference;
        reference.blank();
        reference.mRefNum = ESM::RefNum{
            .mIndex = static_cast<std::uint32_t>(y * sSide + x) * sReferences + i + 1,
            .mContentFile = 0, // the file itself
        };
        reference.mRefID = ESM::RefId::stringRefId("chair");
        reference.mPos.pos[0] = static_cast<float>(i);
        reference.save(writer);
    }
    writer.endRecord(ESM::Cell::sRecordId);
}
} // namespace

OwnContent::OwnContent()
    : mFile(
          std::filesystem::temp_directory_path()
          / std::format("openmw-content-bench-{}.esm", std::chrono::steady_clock::now().time_since_epoch().count())
      ) {
    std::ofstream stream(mFile, std::ios::binary);
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    ESM::ESMWriter writer;
    writer.setVersion();
    writer.setFormatVersion(ESM::DefaultFormatVersion);
    writer.save(stream);
    write<ESM::Class>(writer, "class");
    write<ESM::Race>(writer, "race");
    write<ESM::Static>(writer, "chair");
    for (std::int32_t y = 0; y < sSide; ++y) {
        for (std::int32_t x = 0; x < sSide; ++x) {
            writeCell(writer, x, y);
        }
    }
    writer.close();
}

OwnContent::~OwnContent() {
    std::error_code ignored;
    std::filesystem::remove(mFile, ignored);
}
} // namespace MWWorld
