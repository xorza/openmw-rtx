#pragma once

#include <exception>
#include <filesystem>
#include <string>
#include <utility>

#include <components/esm3/formatversion.hpp>
#include <components/esm3/savedgame.hpp>

namespace Disk {
class FileSystem;
}

namespace ESM {
class ESMReader;
}

namespace MWState {
/// A save of a format this build does not read.
class SaveFormatVersionError : public std::exception {
public:
    SaveFormatVersionError(ESM::FormatVersion version, std::string message)
        : mVersion(version)
        , mMessage(std::move(message)) {}

    const char* what() const noexcept override { return mMessage.c_str(); }

    ESM::FormatVersion getFormatVersion() const { return mVersion; }

private:
    ESM::FormatVersion mVersion;
    std::string mMessage;
};

struct SaveVersionTooOldError : SaveFormatVersionError {
    explicit SaveVersionTooOldError(ESM::FormatVersion version);
};

struct SaveVersionTooNewError : SaveFormatVersionError {
    explicit SaveVersionTooNewError(ESM::FormatVersion version);
};

/// Opens a saved game and answers its profile, with the reader at the record behind it. Throws for a file that is no
/// save, for a format this build does not read, and for a file cut short: every record is walked over first, so what
/// the running game gives way to is whole.
ESM::SavedGame openSave(Disk::FileSystem& disk, ESM::ESMReader& reader, const std::filesystem::path& file);
} // namespace MWState
