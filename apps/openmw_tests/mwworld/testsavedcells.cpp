#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwclass/esm4base.hpp>
#include <apps/openmw/mwclass/misc.hpp>
#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwclass/weapon.hpp>
#include <apps/openmw/mwworld/cellhold.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/containerstore.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/loadedcells.hpp>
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
#include <components/esm3/loadench.hpp>
#include <components/esm3/loadgmst.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadrace.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/esm3/objectstate.hpp>
#include <components/esm4/loadcell.hpp>
#include <components/esm4/loadrefr.hpp>
#include <components/esm4/loadstat.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>

#include "testcontent.hpp"

namespace MWWorld {
namespace {
using testing::ElementsAre;
using testing::IsEmpty;
using testing::UnorderedElementsAre;
using testing::UnorderedElementsAreArray;
using TestingOpenMW::makeContentReference;

const ESM::RefId sHome = ESM::RefId::esm3ExteriorCell(0, 0);
const ESM::RefId sRoom = ESM::RefId::stringRefId("room");
const ESM::RefId sHall = ESM::RefId::stringRefId("hall");
const ESM::RefId sArmoury = ESM::RefId::stringRefId("armoury");
const ESM::RefId sCup = ESM::RefId::stringRefId("cup");
constexpr ESM::FormId sNewerRoom{ .mIndex = 0x100, .mContentFile = 0 };
constexpr ESM::FormId sPillar{ .mIndex = 0x300, .mContentFile = 0 };

template <class Record>
Record makeRecord(const std::string_view id) {
    Record record;
    record.blank();
    record.mId = ESM::RefId::stringRefId(id);
    return record;
}

constexpr std::uint32_t sSpareRooms = LoadedCells::sSpareMost + 8;

ESM::RefId spareRoom(const std::size_t at) {
    return ESM::RefId::stringRefId("spare " + std::to_string(at));
}

ESM::RefNum numberOf(const std::uint32_t index) {
    return { .mIndex = index, .mContentFile = 0 };
}

/// A game over chair 1 and cup 2 in (0, 0), cup 3 in the room, nothing in the hall, staff 4 in the armoury, and empty
/// rooms enough that the others are let go of.
class Game {
public:
    explicit Game(const std::filesystem::path& content) {
        mContent.read(content);
        addNewerRoom();
        mContent.finish();
        mEnvironment.setESMStore(mContent.mStore);
        mEnvironment.setWorldModel(mCells);
        mEnvironment.setLuaManager(mLua);
    }

    CellStore& cell(const ESM::RefId& id) { return mCells.getCell(id); }

    WorldModel& world() { return mCells; }

    CellStore& newerRoom() { return cell(sNewerRoom); }

    /// One more pillar, which no file placed.
    Ptr addPillar(const ESM::RefId& id, const float east) {
        ESM4::Reference added{};
        added.mBaseObj = sPillar;
        added.mCount = 1;
        added.mPos.pos[0] = east;
        const LiveCellRef<ESM4::Static> reference(added, mContent.mStore.get<ESM4::Static>().find(sPillar));
        CellStore& in = cell(id);
        const Ptr ptr(in.insert(&reference), &in);
        mCells.registerPtr(ptr);
        return ptr;
    }

    /// The number of each thing that stands in a cell, in the order the cell lists them.
    std::vector<std::uint32_t> numbersIn(const ESM::RefId& id) {
        std::vector<std::uint32_t> numbers;
        cell(id).forEach([&](const Ptr& ptr) {
            numbers.push_back(ptr.getCellRef().getRefNum().mIndex);
            return true;
        });
        return numbers;
    }

    /// Lets every one of `ids` go, as play does once enough other cells were asked for since.
    void letGo(const std::initializer_list<ESM::RefId> ids) {
        for (std::size_t at = 0; at < LoadedCells::sSpareMost; ++at) {
            cell(spareRoom(at)).load();
        }
        const auto isAnyLoaded
            = [&] { return std::ranges::any_of(ids, [&](const ESM::RefId& id) { return cell(id).isLoaded(); }); };
        for (std::size_t frame = 0; frame < ids.size() + sSpareRooms && isAnyLoaded(); ++frame) {
            mCells.letSpareCellGo();
        }
        ASSERT_FALSE(isAnyLoaded());
    }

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

    /// A newer game's room of pillars 0x201 to 0x204, the last disabled as its parent is, which stands nowhere.
    void addNewerRoom() {
        ESM4::Cell room{};
        room.mId = sNewerRoom;
        room.mCellFlags = ESM4::CELL_Interior;
        mContent.mStore.getWritable<ESM4::Cell>().insertStatic(room);
        ESM4::Cell elsewhere{};
        elsewhere.mId = ESM::FormId{ .mIndex = 0x101, .mContentFile = 0 };
        elsewhere.mCellFlags = ESM4::CELL_Interior;
        mContent.mStore.getWritable<ESM4::Cell>().insertStatic(elsewhere);

        ESM4::Static pillar{};
        pillar.mId = sPillar;
        mContent.mStore.getWritable<ESM4::Static>().insertStatic(pillar);
        auto& references = mContent.mStore.getWritable<ESM4::Reference>();
        ESM4::Reference parent{};
        parent.mId = ESM::FormId{ .mIndex = 0x200, .mContentFile = 0 };
        parent.mParent = elsewhere.mId;
        parent.mBaseObj = sPillar;
        parent.mFlags = ESM4::Rec_Disabled;
        references.insertStatic(parent);
        for (const std::uint32_t index : { 0x201u, 0x202u, 0x203u, 0x204u }) {
            ESM4::Reference reference{};
            reference.mId = ESM::FormId{ .mIndex = index, .mContentFile = 0 };
            reference.mParent = room.mId;
            reference.mBaseObj = sPillar;
            reference.mCount = 1;
            if (index == 0x204) {
                reference.mEsp.parent = parent.mId;
            }
            references.insertStatic(reference);
        }
    }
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

ESM::ObjectState makeState(const std::uint32_t index, const std::string_view name, const std::int32_t count) {
    ESM::ObjectState state;
    state.blank();
    state.mRef = makeContentReference(index, name);
    state.mRef.mCount = count;
    return state;
}

struct SavedCell {
    ESM::RefId mId;
    std::vector<ESM::ObjectState> mObjects;
};

void writeSave(const std::filesystem::path& path, const std::vector<SavedCell>& cells) {
    std::ofstream stream(path, std::ios::binary);
    ESM::ESMWriter writer;
    writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
    writer.save(stream);
    for (const SavedCell& cell : cells) {
        ESM::CellState state;
        state.mId = cell.mId;
        writer.startRecord(ESM::REC_CSTA);
        writer.writeCellId(state.mId);
        state.save(writer);
        for (const ESM::ObjectState& object : cell.mObjects) {
            writer.writeHNT("OBJE", std::uint32_t{ 0 });
            object.save(writer);
        }
        writer.endRecord(ESM::REC_CSTA);
    }
    writer.close();
}

class SavedCellsTest : public testing::Test {
protected:
    SavedCellsTest() {
        MWClass::Static::registerSelf();
        MWClass::Miscellaneous::registerSelf();
        MWClass::Weapon::registerSelf();
        MWClass::ESM4Static::registerSelf();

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

        auto rate = makeRecord<ESM::GameSetting>("fMagicItemRechargePerSecond");
        rate.mValue = ESM::Variant(0.5f);
        file.add(rate);
        auto spark = makeRecord<ESM::Enchantment>("spark");
        spark.mData.mType = ESM::Enchantment::WhenUsed;
        spark.mData.mCharge = 100;
        file.add(spark);
        auto staff = makeRecord<ESM::Weapon>("staff");
        staff.mEnchant = spark.mId;
        file.add(staff);
        file.add(TestingOpenMW::makeRoom("armoury", { { .mReference = makeContentReference(4, "staff") } }));
        for (std::size_t at = 0; at < sSpareRooms; ++at) {
            file.add(TestingOpenMW::makeRoom(spareRoom(at).getRefIdString()));
        }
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
        EXPECT_FALSE(game.cell(id).isLoaded());
        EXPECT_TRUE(game.cell(id).hasState());
    }
    EXPECT_FALSE(game.cell(sHall).hasState());

    game.save(mAgain);
    EXPECT_FALSE(game.cell(sHome).isLoaded());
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
    writeSave(mSave, { { sHome, { makeState(1, "cup", 4), makeState(2, "cup", 0), makeState(1, "cup", 6) } } });

    Game game(mContent);
    game.load(mSave);
    EXPECT_THAT(game.standing(sHome), ElementsAre("cup 0 0", "cup 6 0", "chair 1 0"));
}

/// Who asks for the deleted objects as well gets them whoever asked first, as what unloads a cell has to, and who does
/// not gets and counts the others alone: 1 cup the content put there, 5 added, and 0 left of some more.
TEST_F(SavedCellsTest, theDeletedAreListedWhoeverAskedFirst) {
    const std::vector<std::int32_t> standing{ 1, 5 };
    const std::vector<std::int32_t> all{ 0, 1, 5 };
    for (const bool deletedFirst : { false, true }) {
        Game game(mContent);
        game.addCups(sRoom, 0);
        game.addCups(sRoom, 5);
        CellStore& room = game.cell(sRoom);

        for (const bool withDeleted : { deletedFirst, !deletedFirst }) {
            std::vector<std::int32_t> counts;
            room.forEach(
                [&](const Ptr& ptr) {
                    counts.push_back(ptr.getCellRef().getCount());
                    return true;
                },
                withDeleted
            );
            std::ranges::sort(counts);
            EXPECT_EQ(counts, withDeleted ? all : standing) << "deleted first: " << deletedFirst;
            EXPECT_EQ(room.count(), 2u);
        }
    }
}

/// Everything play can change of a thing, in a cell let go of: it stands as it stood when the cell is asked for again,
/// a save made meanwhile loads nothing, and the save is the one a game makes that let nothing go.
TEST_F(SavedCellsTest, aCellLetGoComesBackAsItWas) {
    const auto play = [](Game& game) {
        putAt(game.placed(sHome, 1), 100);
        game.placed(sHome, 2).getCellRef().setCount(7);
        game.placed(sRoom, 3).getRefData().disable();
        game.addCups(sRoom, 5);
        game.standing(sHall);
    };
    playAndSave(play);

    Game game(mContent);
    play(game);
    game.letGo({ sHome, sRoom, sHall });
    game.save(mAgain);
    for (const ESM::RefId& id : { sHome, sRoom, sHall }) {
        EXPECT_FALSE(game.cell(id).isLoaded());
        EXPECT_TRUE(game.cell(id).hasBeenLoaded());
    }
    EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave)));

    for (std::int32_t round = 0; round < 2; ++round) {
        EXPECT_THAT(game.standing(sHome), ElementsAre("cup 7 0", "chair 1 100"));
        EXPECT_THAT(game.standing(sRoom), ElementsAre("cup 1 0", "cup 5 0"));
        EXPECT_FALSE(game.placed(sRoom, 3).getRefData().isEnabled());
        EXPECT_THAT(game.standing(sHall), IsEmpty());
        game.letGo({ sHome, sRoom, sHall });
    }
    game.save(mAgain);
    EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave)));
}

/// What nobody holds goes, the longest unused first and one at a call, down to what may stand spare.
TEST_F(SavedCellsTest, whatNobodyHoldsIsLetGo) {
    Game game(mContent);
    const auto loaded = [&] { return game.world().getLoadedCells().size(); };
    CellHold held(game.cell(sHome));
    game.cell(sRoom).load();
    for (std::size_t at = 0; at < sSpareRooms; ++at) {
        game.cell(spareRoom(at)).load();
    }
    game.standing(sRoom); // used last, loaded first
    ASSERT_EQ(loaded(), LoadedCells::sSpareMost + 10); // home, the room and 8 more than may be spare

    game.world().letSpareCellGo();
    EXPECT_EQ(loaded(), LoadedCells::sSpareMost + 9);
    EXPECT_FALSE(game.cell(spareRoom(0)).isLoaded());
    for (std::size_t frame = 0; frame < 20; ++frame) {
        game.world().letSpareCellGo();
    }
    EXPECT_EQ(loaded(), LoadedCells::sSpareMost + 1) << "and the one held";
    EXPECT_TRUE(game.cell(sHome).isLoaded());
    EXPECT_TRUE(game.cell(sRoom).isLoaded());
    EXPECT_FALSE(game.cell(spareRoom(8)).isLoaded()); // 41 spare, the 9 oldest gone
    EXPECT_TRUE(game.cell(spareRoom(9)).isLoaded());

    held = CellHold();
    game.cell(spareRoom(0)).load();
    game.world().letSpareCellGo();
    EXPECT_FALSE(game.cell(sHome).isLoaded()) << "nobody holds it any more, and it was used longest ago";
}

/// A chair carried from home into the hall, and a cup carried the other way from the room into home: whichever of the
/// cells goes, each thing stands where it was carried, and is one.
TEST_F(SavedCellsTest, whatWasCarriedStaysWhereItIs) {
    const auto play = [](Game& game) {
        const Ptr chair = game.placed(sHome, 1);
        putAt(chair, 30);
        game.cell(sHome).moveTo(chair, &game.cell(sHall));
        const Ptr cup = game.placed(sRoom, 3);
        putAt(cup, 40);
        game.cell(sRoom).moveTo(cup, &game.cell(sHome));
    };
    playAndSave(play);

    Game game(mContent);
    play(game);
    const auto check = [&](const std::string_view when) {
        EXPECT_THAT(game.standing(sHall), ElementsAre("chair 1 30")) << when;
        EXPECT_THAT(game.standing(sRoom), IsEmpty()) << when;
        EXPECT_THAT(game.standing(sHome), ElementsAre("cup 1 0", "cup 1 40")) << when;
        EXPECT_EQ(game.world().getPtr(numberOf(1)).getCell(), &game.cell(sHall)) << when;
        EXPECT_EQ(game.world().getPtr(numberOf(3)).getCell(), &game.cell(sHome)) << when;
        game.save(mAgain);
        EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave))) << when;
    };
    check("nothing gone");
    game.letGo({ sHall, sHome, sRoom });
    check("all gone");
    {
        const CellHold held(game.cell(sHome));
        game.letGo({ sHall });
        EXPECT_TRUE(game.cell(sRoom).isLoaded()) << "its cup stands in a cell that is held";
        check("the hall gone");
    }
    {
        const CellHold held(game.cell(sHall));
        for (std::size_t at = 0; at < sSpareRooms; ++at) {
            game.cell(spareRoom(at)).load();
            game.world().letSpareCellGo();
        }
        EXPECT_TRUE(game.cell(sHome).isLoaded()) << "its chair stands in the cell held";
        EXPECT_TRUE(game.cell(sRoom).isLoaded()) << "its cup stands in home, which stays";
    }
    check("the hall held");

    // The chair goes on into the room while nothing but its own cell and the hall is loaded.
    game.letGo({ sHall, sHome, sRoom });
    const Ptr chair = game.world().getPtr(numberOf(1));
    ASSERT_EQ(chair.getCell(), &game.cell(sHall));
    chair.getCell()->moveTo(chair, &game.cell(sRoom));
    EXPECT_THAT(game.standing(sRoom), ElementsAre("chair 1 30"));
    EXPECT_THAT(game.standing(sHall), IsEmpty());
    game.letGo({ sHall, sHome, sRoom });
    EXPECT_THAT(game.standing(sRoom), ElementsAre("chair 1 30"));
    EXPECT_EQ(game.world().getPtr(numberOf(1)).getCell(), &game.cell(sRoom));
}

/// Two cells that hold a thing of each other's go together.
TEST_F(SavedCellsTest, cellsThatHoldEachOthersGoTogether) {
    Game game(mContent);
    game.cell(sHome).moveTo(game.placed(sHome, 1), &game.cell(sRoom));
    game.cell(sRoom).moveTo(game.placed(sRoom, 3), &game.cell(sHome));
    game.letGo({ sHome, sRoom });
    EXPECT_THAT(game.standing(sHome), ElementsAre("cup 1 0", "cup 1 0"));
    EXPECT_THAT(game.standing(sRoom), ElementsAre("chair 1 0"));
}

/// A number leads to its object wherever that is, the cell loaded where it went: one of the content's that never
/// changed, one the game made, and one picked up, which left an empty one of its number where it lay. A number of a
/// cell the game was never in leads nowhere, as it always did.
TEST_F(SavedCellsTest, aNumberFindsWhatWasLetGo) {
    writeSave(mSave, { { sHome, { makeState(2, "cup", 0) } }, { sHall, { makeState(2, "cup", 9) } } });
    Game game(mContent);
    EXPECT_TRUE(game.world().getPtr(numberOf(1)).isEmpty());
    EXPECT_FALSE(game.cell(sHome).isLoaded());

    game.load(mSave);
    CellStore& hall = game.cell(sHall);
    ASSERT_EQ(game.world().getPtr(numberOf(2)).getCell(), &hall);
    game.addCups(sRoom, 5);
    ESM::RefNum made;
    game.cell(sRoom).forEach([&](const Ptr& ptr) {
        if (ptr.getCellRef().getCount() == 5) {
            made = ptr.getCellRef().getRefNum();
        }
        return true;
    });
    ASSERT_TRUE(made.isSet());
    ASSERT_FALSE(made.hasContentFile());

    const SafePtr unregistered(game.placed(sArmoury, 4));
    const SafePtr known(game.world().getPtr(made));
    for (const std::initializer_list<ESM::RefId> gone : { std::initializer_list<ESM::RefId>{ sHome, sRoom, sHall },
             std::initializer_list<ESM::RefId>{ sHome }, std::initializer_list<ESM::RefId>{ sHall } }) {
        game.letGo(gone);
        game.cell(sHome).load(); // brings back the empty one
        EXPECT_EQ(game.world().getPtr(numberOf(2)).getCell(), &hall);
        EXPECT_EQ(game.world().getPtr(numberOf(1)).getCell(), &game.cell(sHome));
        EXPECT_EQ(game.world().getPtr(made).getCellRef().getCount(), 5);
        EXPECT_EQ(known.ptrOrEmpty().getCell(), &game.cell(sRoom));
    }
    game.letGo({ sArmoury });
    EXPECT_FALSE(game.cell(sArmoury).isLoaded());
    EXPECT_EQ(unregistered.ptrOrEmpty().getBase(), game.placed(sArmoury, 4).getBase());
}

/// Who asks for an object through its number each frame uses its cell, which outlasts those nobody asks for.
TEST_F(SavedCellsTest, anObjectAskedForByNumberKeepsItsCell) {
    Game game(mContent);
    game.cell(sHome).load();
    game.cell(sRoom).load();
    game.cell(sHall).load();
    const SafePtr byHandle(game.placed(sHome, 1));
    const ESM::RefNum byNumber = game.placed(sRoom, 3).getCellRef().getRefNum();
    game.world().registerPtr(game.placed(sHome, 1));
    game.world().registerPtr(game.placed(sRoom, 3));
    for (std::size_t at = 0; at < sSpareRooms; ++at) {
        game.cell(spareRoom(at)).load();
        EXPECT_FALSE(byHandle.ptrOrEmpty().isEmpty());
        EXPECT_FALSE(game.world().getPtr(byNumber).isEmpty());
        game.world().letSpareCellGo();
    }
    EXPECT_TRUE(game.cell(sHome).isLoaded());
    EXPECT_TRUE(game.cell(sRoom).isLoaded());
    EXPECT_FALSE(game.cell(sHall).isLoaded());
    EXPECT_TRUE(game.cell(sHome).hasBeenLoaded());
}

/// A hold of an object is one of the cell it stands in, or of that of whoever carries it, for as long as the hold is.
TEST_F(SavedCellsTest, aHoldOfAnObjectKeepsItsCell) {
    Game game(mContent);
    const Ptr chair = game.placed(sHome, 1);
    const Ptr holder = game.placed(sRoom, 3);
    game.world().registerPtr(holder);
    ContainerStore inside;
    inside.setPtr(holder);
    Ptr carried(chair.mRef);
    carried.setContainerStore(&inside);

    CellHold ofChair{ ConstPtr(chair) };
    CellHold ofCarried{ ConstPtr(carried) };
    const CellHold ofNothing{ ConstPtr() };
    game.letGo({ sArmoury });
    for (std::size_t frame = 0; frame < sSpareRooms; ++frame) {
        game.world().letSpareCellGo();
    }
    EXPECT_TRUE(game.cell(sHome).isLoaded());
    EXPECT_TRUE(game.cell(sRoom).isLoaded());

    ofChair = CellHold();
    game.letGo({ sHome });
    EXPECT_TRUE(game.cell(sRoom).isLoaded());
    ofCarried = CellHold();
    game.letGo({ sRoom });
}

/// A taken thing keeps its number and the empty one it left has it too, both in one cell: the number is the thing's,
/// whichever of the two is read first.
TEST_F(SavedCellsTest, aNumberIsTheThingsAndNotTheEmptyOnes) {
    writeSave(
        mSave,
        { { sHome, { makeState(2, "cup", 0), makeState(2, "staff", 9) } },
            { sArmoury, { makeState(4, "cup", 8), makeState(4, "staff", 0) } } }
    );
    Game game(mContent);
    game.load(mSave);
    for (std::int32_t round = 0; round < 2; ++round) {
        EXPECT_EQ(game.world().getPtr(numberOf(2)).getCellRef().getCount(), 9);
        EXPECT_EQ(game.world().getPtr(numberOf(4)).getCellRef().getCount(), 8);
        game.letGo({ sHome, sArmoury });
    }
}

/// **A cell of a newer game's goes too, and what play changed in it comes back as it was**, which no save has a form
/// for: the same objects, in the content's order, with what was made there last. What the content disables is no
/// change.
TEST_F(SavedCellsTest, aNewerGamesCellComesBackAsItWas) {
    Game game(mContent);
    CellStore& newer = game.newerRoom();
    const ESM::RefId room = sNewerRoom;
    const LiveCellRefBase* const moved = game.placed(room, 0x202).getBase();
    const LiveCellRefBase* const gone = game.placed(room, 0x203).getBase();
    putAt(game.placed(room, 0x202), 7);
    game.placed(room, 0x203).getRefData().disable();
    const Ptr made = game.addPillar(room, 9);
    const ESM::RefNum madeNumber = made.getCellRef().getRefNum();
    const std::vector<std::uint32_t> order = game.numbersIn(room);
    EXPECT_THAT(order, UnorderedElementsAre(0x201, 0x202, 0x203, 0x204, madeNumber.mIndex));

    for (std::size_t time = 0; time < 2; ++time) {
        game.letGo({ room });
        EXPECT_TRUE(newer.hasKeptChanges());
        EXPECT_EQ(game.world().getPtr(numberOf(0x202)).getBase(), moved) << "found by its number, which loads";
        EXPECT_TRUE(newer.isLoaded());
        EXPECT_EQ(game.placed(room, 0x202).getRefData().getPosition().pos[0], 7);
        EXPECT_EQ(game.placed(room, 0x203).getBase(), gone);
        EXPECT_FALSE(game.placed(room, 0x203).getRefData().isEnabled());
        EXPECT_FALSE(game.placed(room, 0x204).getRefData().isEnabled()) << "its parent is disabled";
        EXPECT_FALSE(game.placed(room, 0x204).getRefData().hasChanged());
        EXPECT_EQ(game.world().getPtr(madeNumber).getBase(), made.getBase());
        EXPECT_EQ(game.numbersIn(room), order);
    }
}

/// A newer game's cell with nothing changed leaves nothing, and its objects are found by number all the same.
TEST_F(SavedCellsTest, aNewerGamesCellUntouchedLeavesNothing) {
    Game game(mContent);
    CellStore& newer = game.newerRoom();
    newer.load();
    game.letGo({ sNewerRoom });
    EXPECT_FALSE(newer.hasKeptChanges());
    EXPECT_EQ(game.world().getPtr(numberOf(0x201)).getCell(), &newer);
}

/// What no save has a form for is the object, whatever cell it stands in.
TEST_F(SavedCellsTest, aNewerGamesObjectStaysInAnOldCell) {
    Game game(mContent);
    const Ptr made = game.addPillar(sHall, 9);
    const ESM::RefNum number = made.getCellRef().getRefNum();
    game.letGo({ sHall });
    EXPECT_EQ(game.world().getPtr(number), made);
    EXPECT_EQ(game.numbersIn(sHall), std::vector<std::uint32_t>{ number.mIndex });
}

/// An object moved between an old cell and a newer game's stands where it was put, whichever of them owns it, and the
/// save of cells let go is the save of cells loaded.
TEST_F(SavedCellsTest, whatMovedToAndFromANewerGamesCellStaysThere) {
    Game game(mContent);
    CellStore& newer = game.newerRoom();
    const ESM::RefId room = sNewerRoom;
    game.cell(sHome).moveTo(game.placed(sHome, 1), &newer);
    newer.moveTo(game.placed(room, 0x202), &game.cell(sHall));
    putAt(game.world().getPtr(numberOf(0x202)), 7);
    game.save(mSave);
    game.letGo({ sHome, sHall, room });
    game.save(mAgain);
    EXPECT_THAT(recordsOf(mAgain), UnorderedElementsAreArray(recordsOf(mSave)));

    EXPECT_EQ(game.world().getPtr(numberOf(1)).getCell(), &newer);
    const Ptr pillar = game.world().getPtr(numberOf(0x202));
    EXPECT_EQ(pillar.getCell(), &game.cell(sHall));
    EXPECT_EQ(pillar.getRefData().getPosition().pos[0], 7);
    EXPECT_THAT(game.numbersIn(room), UnorderedElementsAre(0x201, 0x203, 0x204, 1));
}

/// A name leads to what stands, and no cell is loaded that does not hold one.
TEST_F(SavedCellsTest, aNameFindsWhatWasLetGo) {
    Game game(mContent);
    const ESM::RefId chair = ESM::RefId::stringRefId("chair");
    game.cell(sHome).moveTo(game.placed(sHome, 1), &game.cell(sHall));
    game.standing(sRoom);
    game.letGo({ sHome, sHall, sRoom });

    const Ptr found = game.world().getPtrByRefId(chair);
    EXPECT_EQ(found.getCell(), &game.cell(sHall));
    EXPECT_FALSE(game.cell(sRoom).isLoaded()) << "no chair was ever there";

    game.letGo({ sHome, sHall, sRoom });
    EXPECT_EQ(game.world().getAll(sCup).size(), 2);
    EXPECT_FALSE(game.cell(sHall).isLoaded()) << "no cup is there";
}

/// Half a point a second, of a hundred: what was let go at 10 stands at 20 after twenty seconds, whether it is asked
/// for or saved, and one that is full changes nothing.
TEST_F(SavedCellsTest, aStaffChargesWhereverItIs) {
    const auto chargeIn = [](Game& game) { return game.placed(sArmoury, 4).getCellRef().getEnchantmentCharge(); };
    playAndSave([&](Game& game) {
        game.placed(sArmoury, 4).getCellRef().setEnchantmentCharge(10);
        game.letGo({ sArmoury });
        game.world().recharge(20); // 10 + 20 * 0.5
        EXPECT_FALSE(game.cell(sArmoury).isLoaded());
        EXPECT_EQ(chargeIn(game), 20);

        game.world().recharge(10); // 20 + 10 * 0.5, loaded
        EXPECT_EQ(chargeIn(game), 25);

        game.letGo({ sArmoury });
        EXPECT_EQ(chargeIn(game), 25) << "what passed before is not counted again";

        game.letGo({ sArmoury });
        game.world().recharge(30); // 25 + 30 * 0.5
        game.save(mAgain);
        EXPECT_FALSE(game.cell(sArmoury).isLoaded()) << "the save caught it up and let it go again";
    });
    EXPECT_THAT(recordsOf(mSave), UnorderedElementsAreArray(recordsOf(mAgain)));

    Game game(mContent);
    game.load(mSave);
    EXPECT_EQ(chargeIn(game), 40);
}
} // namespace
} // namespace MWWorld
