#include "keptreferences.hpp"

#include <ios>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

#include <components/esm/defs.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>

#include "cellstore.hpp"
#include "worldmodel.hpp"

namespace MWWorld {
namespace {
/// A saved game of one cell's record, in memory.
struct OneRecord {
    std::ostringstream mStream{ std::ios::binary };
    ESM::ESMWriter mWriter;

    OneRecord() {
        mWriter.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        mWriter.save(mStream);
        mWriter.startRecord(ESM::REC_CSTA);
    }

    std::string finish() && {
        mWriter.endRecord(ESM::REC_CSTA);
        mWriter.close();
        return std::move(mStream).str();
    }
};

const std::string& getEmptyRecord() {
    static const std::string record = OneRecord().finish();
    return record;
}
} // namespace

KeptReferences::KeptReferences(const CellStore& loaded) {
    OneRecord record;
    loaded.writeReferences(record.mWriter);
    std::string bytes = std::move(record).finish();
    mSubrecords.assign(bytes, getEmptyRecord().size());
}

void KeptReferences::readInto(CellStore& cell, WorldModel& world) const {
    if (mSubrecords.empty()) {
        return;
    }
    OneRecord record;
    writeTo(record.mWriter);

    ESM::ESMReader reader;
    reader.open(std::make_unique<std::istringstream>(std::move(record).finish(), std::ios::binary), "a kept cell");
    reader.getRecName();
    reader.getRecHeader();
    world.readReferences(reader, cell);
}

void KeptReferences::writeTo(ESM::ESMWriter& writer) const {
    writer.write(mSubrecords.data(), mSubrecords.size());
}
} // namespace MWWorld
