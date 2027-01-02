#pragma once

#include <filesystem>
#include <list>

#include "character.hpp"

namespace Disk {
class FileSystem;
}

namespace MWState {
class CharacterManager {
    Disk::FileSystem& mDisk;
    std::filesystem::path mPath;

    // Uses std::list, so that mCurrent stays valid when characters are deleted
    std::list<Character> mCharacters;

    Character* mCurrent = nullptr;
    std::string mGame;

private:
    std::list<Character>::iterator findCharacter(const MWState::Character* character);

public:
    CharacterManager(Disk::FileSystem& disk, std::filesystem::path saves, const std::vector<std::string>& contentFiles);
    ~CharacterManager() = default;
    CharacterManager(const CharacterManager&) = delete;
    CharacterManager& operator=(const CharacterManager&) = delete;

    Character* getCurrentCharacter();
    ///< @note May return null

    void deleteSlot(const MWState::Slot* slot, const Character*& character);

    Character* createCharacter(const std::string& name);
    ///< Create new character within saved game management
    /// \param name Name for the character (does not need to be unique)

    void setCurrentCharacter(const Character* character);

    std::list<Character>::const_iterator begin() const;

    std::list<Character>::const_iterator end() const;
};
} // namespace MWState
