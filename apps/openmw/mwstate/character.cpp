#include "character.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <sstream>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/common/text/utf8stream.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/filestat.hpp>

namespace {
constexpr std::string_view saveExtension = ".omwsave";
}

bool MWState::operator<(const Slot& left, const Slot& right) {
    return left.mTimeStamp < right.mTimeStamp;
}

bool MWState::operator<(const Character& left, const Character& right) {
    if (left.mSlots.empty() && right.mSlots.empty()) {
        return left.mPath < right.mPath;
    }
    if (left.mSlots.empty()) {
        return false;
    }
    if (right.mSlots.empty()) {
        return true;
    }
    return right.mSlots.back() < left.mSlots.back();
}

std::vector<Disk::Entry> MWState::listSaves(Disk::FileSystem& disk, const std::filesystem::path& folder) {
    if (const Result<void, std::error_code> made = disk.makeFolders(folder); !made.isOk()) {
        throw std::filesystem::filesystem_error("the saves' folder could not be made", folder, made.error());
    }
    Result<std::vector<Disk::Entry>, std::error_code> entries = disk.list(folder);
    if (!entries.isOk()) {
        throw std::filesystem::filesystem_error("the saves could not be listed", folder, entries.error());
    }
    return std::move(entries.value());
}

std::string_view MWState::getFirstGameFile(const std::vector<std::string>& contentFiles) {
    for (const std::string& c : contentFiles) {
        if (Common::ciEndsWith(c, ".esm") || Common::ciEndsWith(c, ".omwgame")) {
            return c;
        }
    }
    return {};
}

void MWState::Character::addSlot(const std::filesystem::path& path, const std::string& game) {
    Slot slot;
    slot.mPath = path;
    const Result<Platform::FileStat, std::error_code> stat = mDisk.stat(path);
    if (!stat.isOk()) {
        throw std::filesystem::filesystem_error("the save's time could not be asked", path, stat.error());
    }
    slot.mTimeStamp = stat.value().mModified;

    ESM::ESMReader reader;
    reader.open(mDisk, slot.mPath);

    if (reader.getRecName() != ESM::REC_SAVE) {
        return; // invalid save file -> ignore
    }

    reader.getRecHeader();

    slot.mProfile.load(reader);

    if (!Common::ciEqual(getFirstGameFile(slot.mProfile.mContentFiles), game)) {
        return; // this file is for a different game -> ignore
    }

    mSlots.push_back(std::move(slot));
}

void MWState::Character::addSlot(const ESM::SavedGame& profile) {
    Slot slot;

    std::ostringstream stream;

    // The profile description is user-supplied, so we need to escape the path
    Utf8Stream description(profile.mDescription);
    while (!description.eof()) {
        auto c = description.consume();
        if (c <= 0x7F
            && std::isalnum(
                static_cast<std::int32_t>(c)
            )) { // Ignore multibyte characters and non alphanumeric characters
            stream << static_cast<char>(c);
        } else {
            stream << '_';
        }
    }

    slot.mPath = mPath / std::format("{}{}", stream.str(), saveExtension);

    // Append an index if necessary to ensure a unique file
    std::int32_t i = 0;
    while (mDisk.exists(slot.mPath)) {
        slot.mPath = mPath / std::format("{} - {}{}", stream.str(), ++i, saveExtension);
    }

    slot.mProfile = profile;
    slot.mTimeStamp = std::filesystem::file_time_type::clock::now();

    mSlots.push_back(std::move(slot));
}

MWState::Character::Character(Disk::FileSystem& disk, std::filesystem::path saves, const std::string& game)
    : mDisk(disk)
    , mPath(std::move(saves)) {
    for (const Disk::Entry& entry : listSaves(mDisk, mPath)) {
        // Skip files that aren't saves, e.g. a temporary file left by an interrupted save.
        if (!Common::ciEndsWith(Files::pathToUnicodeString(entry.mPath.filename()), saveExtension)) {
            continue;
        }

        try {
            addSlot(entry.mPath, game);
        } catch (const std::exception& e) {
            Log(Debug::Warning) << "Failed to add slot for game \"" << game << "\" save " << entry.mPath << ": "
                                << e.what();
        }
    }

    std::ranges::sort(mSlots, std::less<>{});
}

void MWState::Character::cleanup() {
    if (mSlots.empty()) {
        // All slots are gone, no need to keep the empty directory. One that still holds something, as a save whose
        // header would not parse, is not removed, which the system would do where it is a link.
        if (const Result<std::vector<Disk::Entry>, std::error_code> left = mDisk.list(mPath);
            left.isOk() && left.value().empty()) {
            std::ignore = mDisk.remove(mPath);
        }
    }
}

const MWState::Slot* MWState::Character::createSlot(const ESM::SavedGame& profile) {
    addSlot(profile);

    return &mSlots.back();
}

void MWState::Character::deleteSlot(const Slot* slot) {
    std::ptrdiff_t index = slot - mSlots.data();

    if (index < 0 || static_cast<std::size_t>(index) >= mSlots.size()) {
        // sanity check; not entirely reliable
        throw std::logic_error("slot not found");
    }

    if (const Result<bool, std::error_code> removed = mDisk.remove(slot->mPath); !removed.isOk()) {
        throw std::filesystem::filesystem_error("the save could not be removed", slot->mPath, removed.error());
    }

    mSlots.erase(mSlots.begin() + index);
}

const MWState::Slot* MWState::Character::updateSlot(const Slot* slot, const ESM::SavedGame& profile) {
    std::ptrdiff_t index = slot - mSlots.data();

    if (index < 0 || static_cast<std::size_t>(index) >= mSlots.size()) {
        // sanity check; not entirely reliable
        throw std::logic_error("slot not found");
    }

    Slot newSlot = *slot;
    newSlot.mProfile = profile;
    newSlot.mTimeStamp = std::filesystem::file_time_type::clock::now();

    mSlots.erase(mSlots.begin() + index);

    mSlots.push_back(std::move(newSlot));

    return &mSlots.back();
}

MWState::Character::SlotIterator MWState::Character::begin() const {
    return mSlots.rbegin();
}

MWState::Character::SlotIterator MWState::Character::end() const {
    return mSlots.rend();
}

const ESM::SavedGame& MWState::Character::getSignature() const {
    if (mSlots.empty()) {
        throw std::logic_error("character signature not available");
    }

    const auto tiePlayerLevelAndTimeStamp
        = [](const Slot& v) { return std::tie(v.mProfile.mPlayerLevel, v.mTimeStamp); };

    const auto lessByPlayerLevelAndTimeStamp
        = [&](const Slot& l, const Slot& r) { return tiePlayerLevelAndTimeStamp(l) < tiePlayerLevelAndTimeStamp(r); };

    return std::ranges::max_element(mSlots, lessByPlayerLevelAndTimeStamp)->mProfile;
}

const std::filesystem::path& MWState::Character::getPath() const {
    return mPath;
}
