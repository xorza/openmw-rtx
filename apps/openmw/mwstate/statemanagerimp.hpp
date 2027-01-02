#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <utility>

#include <apps/openmw/mwbase/statemanager.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

#include "charactermanager.hpp"

namespace Disk {
class FileSystem;
}

namespace Vitals {
class Board;
}

namespace MWState {
/// A save took over a second, by its name.
inline constexpr Vitals::Flag sSaveSlow{ .mName = "save-slow", .mWeight = Vitals::Weight::Sign };

class StateManager : public MWBase::StateManager {
private:
    struct NewGameRequest {
        bool mBypass;
    };

    bool mQuitRequest = false;
    bool mAskLoadRecent = false;
    std::optional<NewGameRequest> mNewGameRequest;
    std::optional<std::pair<const Character*, std::filesystem::path>> mLoadRequest;
    State mState = State_NoGame;
    Disk::FileSystem& mDisk;
    Vitals::Board& mBoard;
    Vitals::Figure mSaveTook;
    Vitals::Figure mSaveSize;
    CharacterManager mCharacterManager;
    double mTimePlayed = 0;
    std::filesystem::path mLastSavegame;

    void cleanup(bool force = false);

    /// Says that a save was not loaded, over the running game where there still is one and over the main menu
    /// otherwise.
    void reportLoadError(const std::string& exceptionText, const std::string& messageBoxText);

    bool confirmLoading(const std::vector<std::string_view>& missingFiles) const;

    void writeScreenshot(std::vector<char>& imageData) const;

    std::map<std::int32_t, std::int32_t> buildContentFileIndexMap(const ESM::ESMReader& reader) const;

public:
    StateManager(
        Disk::FileSystem& disk,
        Vitals::Board& board,
        const std::filesystem::path& saves,
        const std::vector<std::string>& contentFiles
    );

    void requestQuit() override;

    bool hasQuitRequest() const override;

    void askLoadRecent() override;

    void requestNewGame(bool bypass) override { mNewGameRequest = NewGameRequest{ .mBypass = bypass }; }

    void requestLoad(const Character* character, const std::filesystem::path& filepath) override {
        mLoadRequest.emplace(character, filepath);
    }

    State getState() const override;

    void newGame(bool bypass = false) override;
    ///< Start a new game.
    ///
    /// \param bypass Skip new game mechanics.

    void endGame();

    void resumeGame() override;

    void deleteGame(const MWState::Character* character, const MWState::Slot* slot) override;
    ///< Delete a saved game slot from this character. If all save slots are deleted, the character will be deleted
    ///< too.

    void saveGame(std::string_view description, const Slot* slot = nullptr) override;
    ///< Write a saved game to \a slot or create a new slot if \a slot == 0.
    ///
    /// \note Slot must belong to the current character.

    /// Saves a file, using supplied filename, overwritting if needed
    /** This is mostly used for quicksaving and autosaving, for they use the same name over and over again
        \param name Name of save, defaults to "Quicksave"**/
    void quickSave(std::string name = "Quicksave") override;

    /// Loads the last saved file
    /** Used for quickload **/
    void quickLoad() override;

    void loadGame(const std::filesystem::path& filepath) override;
    ///< Load a saved game directly from the given file path. This will search the CharacterManager
    /// for a Character containing this save file, and set this Character current if one was found.
    /// Otherwise, a new Character will be created.

    void loadGame(const Character* character, const std::filesystem::path& filepath) override;
    ///< Load a saved game file belonging to the given character.

    Character* getCurrentCharacter() override;
    ///< @note May return null.

    CharacterIterator characterBegin() override;
    ///< Any call to SaveGame and getCurrentCharacter can invalidate the returned
    /// iterator.

    CharacterIterator characterEnd() override;

    void update(float duration);
};
} // namespace MWState
