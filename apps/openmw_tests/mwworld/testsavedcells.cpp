#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwclass/misc.hpp>
#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/openmw/mwworld/store.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <apps/openmw_tests/mwlua/quietlua.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/defs.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/cellstate.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadclas.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadrace.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/objectstate.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>

#include "testcontent.hpp"

namespace MWWorld {
namespace {
using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAreArray;
using TestingOpenMW::makeContentReference;

const ESM::RefId sHome = ESM::RefId::esm3ExteriorCell(0, 0);
const ESM::RefId sRoom = ESM::RefId::stringRefId("room");
const ESM::RefId sHall = ESM::RefId::stringRefId("hall");
const ESM::RefId sCup = ESM::RefId::stringRefId("cup");

template <class Record>
Record makeRecord(const std::string_view id) {
    Record record;
    record.blank();
    record.mId = ESM::RefId::stringRefId(id);
    return record;
}

/// A game over chair 1 and cup 2 in (0, 0), cup 1 in the room and nothing in the hall.
class Game {
public:
    explicit Game(const std::filesystem::path& content) {
        mContent.read(content);
        mContent.finish();
        mEnvironment.setESMStore(mContent.mStore);
        mEnvironment.setWorldModel(mCells);
        mEnvironment.setLuaManager(mLua);
    }

    CellStore& cell(const ESM::RefId& id, const bool isLoaded = true) { return mCells.getCell(id, isLoaded); }

    /// The reference of a number in the cell its file put it in.
    Ptr placed(const ESM::RefId& id, const std::uint32_t index) {
        Ptr found;
        cell(id).forEach(
            [&](const Ptr& ptr) {
                if (ptr.getCellRef().getRefNum().mIndex == index) {
                    found = ptr;
                }
                return true;
            },
            true
        );
        return found;
    }

    /// So many more cups, which no file placed.
    void addCups(const ESM::RefId& id, const std::int32_t count) {
        ESM::CellRef added;
        added.blank();
        added.mRefID = sCup;
        added.mCount = count;
        const LiveCellRef<ESM::Miscellaneous> reference(added, mContent.mStore.get<ESM::Miscellaneous>().find(sCup));
        CellStore& in = cell(id);
        mCells.registerPtr(Ptr(in.insert(&reference), &in));
    }

    /// Every accessible thing in a cell, as its name, its count and how far east it stands.
    std::vector<std::string> standing(const ESM::RefId& id) {
        std::vector<std::string> all;
        cell(id).forEach([&](const Ptr& ptr) {
            all.push_back(
                ptr.getCellRef().getRefId().getRefIdString() + ' ' + std::to_string(ptr.getCellRef().getCount()) + ' '
                + std::to_string(static_cast<std::int32_t>(ptr.getRefData().getPosition().pos[0]))
            );
            return true;
        });
        return all;
    }

    void save(const std::filesystem::path& path) {
        std::ofstream stream(path, std::ios::binary);
        ESM::ESMWriter writer;
        writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        writer.save(stream);
        Loading::Listener listener;
        mCells.write(writer, listener);
        writer.close();
    }

    std::vector<CellStore::SavedChange> load(const std::filesystem::path& path) {
        Disk::FileSystem disk;
        ESM::ESMReader reader;
        reader.open(disk, path);
        std::vector<CellStore::SavedChange> changes;
        while (reader.hasMoreRecs()) {
            EXPECT_EQ(reader.getRecName(), ESM::REC_CSTA);
            reader.getRecHeader();
            for (const CellStore::SavedChange& change : mCells.readCellState(reader)) {
                changes.push_back(change);
            }
        }
        return changes;
    }

private:
    MWBase::Environment mEnvironment;
    MWLua::Testing::QuietLua mLua;
    Testing::TestContent mContent;
    WorldModel mCells{ mContent.mStore };
};

/// The records of a save, byte for byte. The cells are written in no order.
std::vector<std::string> recordsOf(const std::filesystem::path& path) {
    Disk::FileSystem disk;
    std::ifstream stream(path, std::ios::binary);
    const std::string bytes(std::istreambuf_iterator<char>(stream), {});
    std::vector<std::string> records;
    ESM::ESMReader reader;
    reader.open(disk, path);
    while (reader.hasMoreRecs()) {
        const std::size_t start = reader.getFileOffset();
        reader.getRecName();
        reader.getRecHeader();
        reader.skipRecord();
        records.push_back(bytes.substr(start, reader.getFileOffset() - start));
    }
    return records;
}

class SavedCellsTest : public testing::Test {
protected:
    SavedCellsTest() {
        MWClass::Static::registerSelf();
        MWClass::Miscellaneous::registerSelf();

        TestingOpenMW::ContentFile file(mContent);
        file.add(makeRecord<ESM::Class>("class"));
        file.add(makeRecord<ESM::Race>("race"));
        file.add(makeRecord<ESM::Static>("chair"));
        file.add(makeRecord<ESM::Miscellaneous>("cup"));
        file.add(
            TestingOpenMW::makeOutdoors(
                { 0, 0 },
                { { .mReference = makeContentReference(1, "chair") }, { .mReference = makeContentReference(2, "cup") } }
            )
        );
        file.add(TestingOpenMW::makeRoom("room", { { .mReference = makeContentReference(3, "cup") } }));
        file.add(TestingOpenMW::makeRoom("hall"));
    }

    /// What `play` left, saved.
    void playAndSave(const std::function<void(Game&)>& play) {
        Game game(mContent);
        play(game);
        game.save(mSave);
    }

    std::filesystem::path mContent = TestingOpenMW::outputFilePath("content.esm");
    std::filesystem::path mSave = TestingOpenMW::outputFilePath("save.omwsave");
    std::filesystem::path mAgain = TestingOpenMW::outputFilePath("again.omwsave");
};

void putAt(const Ptr& ptr, const float east) {
    ESM::Position position = ptr.getRefData().getPosition();
    position.pos[0] = east;
    ptr.getRefData().setPosition(position);
}

/// A cell that was only walked through keeps what the save says of it and is not built, neither by the load nor by the
/// next save, which says the same.
TEST_F(SavedCellsTest, aCellWithNothingSavedIsNotBuilt) {
    playAndSave([](Game& game) {
        game.standing(sHome);
        game.standing(sRoom);
    });

    Game game(mContent);
    EXPECT_THAT(game.load(mSave), IsEmpty());
    for (const ESM::RefId& id : { sHome, sRoom }) {
        EXPECT_EQ(game.cell(id, false).getState(), CellStore::State_Unloaded);
        EXPECT_TRUE(game.cell(id, false).hasState());
    }
    EXPECT_FALSE(game.cell(sHall, false).hasState());

    game.save(mAgain);
    EXPECT_EQ(game.cell(sHome, false).getState(), CellStore::State_Unloaded);
    EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave)));
    EXPECT_THAT(game.standing(sHome), ElementsAre("cup 1 0", "chair 1 0"));
}

TEST_F(SavedCellsTest, whatChangedComesBack) {
    playAndSave([](Game& game) {
        putAt(game.placed(sHome, 1), 100);
        game.placed(sHome, 2).getCellRef().setCount(7);
        game.placed(sRoom, 3).getRefData().disable();
        game.addCups(sRoom, 5);
    });

    Game game(mContent);
    const std::vector<CellStore::SavedChange> changes = game.load(mSave);
    EXPECT_THAT(game.standing(sHome), ElementsAre("cup 7 0", "chair 1 100"));
    EXPECT_THAT(game.standing(sRoom), ElementsAre("cup 1 0", "cup 5 0"));

    ASSERT_EQ(changes.size(), 2); // the cup of seven stands where it stood
    const bool isHomeFirst = changes[0].mPlaced == game.placed(sHome, 1);
    const CellStore::SavedChange& moved = changes[isHomeFirst ? 0 : 1];
    const CellStore::SavedChange& disabled = changes[isHomeFirst ? 1 : 0];
    EXPECT_EQ(moved.mPlaced, game.placed(sHome, 1));
    EXPECT_EQ(moved.mNow, moved.mPlaced);
    EXPECT_TRUE(moved.mIsMoved);
    EXPECT_EQ(disabled.mPlaced, game.placed(sRoom, 3));
    EXPECT_FALSE(disabled.mIsMoved);
    EXPECT_FALSE(disabled.mPlaced.getRefData().isEnabled());

    game.save(mAgain);
    EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave)));
}

/// An object carried into another cell stands there alone, and the change names both cells.
TEST_F(SavedCellsTest, whatWentToAnotherCellStandsThereAlone) {
    playAndSave([](Game& game) {
        const Ptr chair = game.placed(sHome, 1);
        putAt(chair, 30);
        game.cell(sHome).moveTo(chair, &game.cell(sHall));
    });

    Game game(mContent);
    const std::vector<CellStore::SavedChange> changes = game.load(mSave);
    EXPECT_THAT(game.standing(sHome), ElementsAre("cup 1 0"));
    EXPECT_THAT(game.standing(sHall), ElementsAre("chair 1 30"));
    ASSERT_EQ(changes.size(), 1);
    EXPECT_EQ(changes[0].mPlaced.getCell(), &game.cell(sHome));
    EXPECT_EQ(changes[0].mNow.getCell(), &game.cell(sHall));
    EXPECT_TRUE(changes[0].mIsMoved);

    game.save(mAgain);
    EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave)));
}

/// A saved object is the content's of its number and its name. One deleted stays as the save has it, one the content
/// has named otherwise since is an object of its own, and a second one saved of that number and name changes the first.
TEST_F(SavedCellsTest, aSavedObjectIsFoundByNumberAndName) {
    const auto makeState = [](const std::uint32_t index, const std::string_view name, const std::int32_t count) {
        ESM::ObjectState state;
        state.blank();
        state.mRef = makeContentReference(index, name);
        state.mRef.mCount = count;
        return state;
    };
    {
        std::ofstream stream(mSave, std::ios::binary);
        ESM::ESMWriter writer;
        writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        writer.save(stream);
        ESM::CellState state;
        state.mId = sHome;
        writer.startRecord(ESM::REC_CSTA);
        writer.writeCellId(state.mId);
        state.save(writer);
        for (const ESM::ObjectState& object :
            { makeState(1, "cup", 4), makeState(2, "cup", 0), makeState(1, "cup", 6) }) {
            writer.writeHNT("OBJE", std::uint32_t{ 0 });
            object.save(writer);
        }
        writer.endRecord(ESM::REC_CSTA);
        writer.close();
    }

    Game game(mContent);
    game.load(mSave);
    EXPECT_THAT(game.standing(sHome), ElementsAre("cup 0 0", "cup 6 0", "chair 1 0"));
}
} // namespace
} // namespace MWWorld
