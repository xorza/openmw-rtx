#include "savefile.hpp"

#include <stdexcept>
#include <string>

#include <components/esm/defs.hpp>
#include <components/esm/esmcommon.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/formatversion.hpp>

namespace MWState {
SaveVersionTooOldError::SaveVersionTooOldError(const ESM::FormatVersion version)
    : SaveFormatVersionError(version, "format version " + std::to_string(version) + " is too old") {}

SaveVersionTooNewError::SaveVersionTooNewError(const ESM::FormatVersion version)
    : SaveFormatVersionError(version, "format version " + std::to_string(version) + " is too new") {}

ESM::SavedGame openSave(Disk::FileSystem& disk, ESM::ESMReader& reader, const std::filesystem::path& file) {
    reader.open(disk, file);

    const ESM::FormatVersion version = reader.getFormatVersion();
    if (version > ESM::CurrentSaveGameFormatVersion) {
        throw SaveVersionTooNewError(version);
    }
    if (version < ESM::MinSupportedSaveGameFormatVersion) {
        throw SaveVersionTooOldError(version);
    }

    if (reader.getRecName() != ESM::REC_SAVE) {
        throw std::runtime_error("not a saved game");
    }
    reader.getRecHeader();
    ESM::SavedGame profile;
    profile.load(reader);

    const ESM::ESM_Context first = reader.getContext();
    while (reader.hasMoreRecs()) {
        reader.getRecName();
        reader.getRecHeader();
        reader.skipRecord();
    }
    reader.restoreContext(first);
    return profile;
}
} // namespace MWState
