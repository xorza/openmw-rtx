#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <components/cellreferences/cellreferences.hpp>
#include <components/cellreferences/cellreferencesbuilder.hpp>
#include <components/cellreferences/placedreference.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>

namespace ESM {
namespace {
using testing::ElementsAre;
using testing::IsEmpty;
using TestingOpenMW::ContentCell;
using TestingOpenMW::makeContentReference;
using TestingOpenMW::makeOutdoors;
using TestingOpenMW::makeRoom;

RefId named(const std::string_view name) {
    return RefId::stringRefId(name);
}

/// Every cell of `path`, with `visit` handed the reader where the references begin.
template <class Visit>
void visitCells(const std::filesystem::path& path, Visit&& visit) {
    Disk::FileSystem disk;
    ESMReader reader;
    reader.setIndex(0);
    reader.open(disk, path);
    while (reader.hasMoreRecs()) {
        reader.getRecName();
        reader.getRecHeader();
        Cell cell;
        bool isDeleted = false;
        cell.load(reader, isDeleted, false);
        visit(reader, cell.mId);
        reader.skipRecord();
    }
}

std::filesystem::path writeFile(const std::initializer_list<ContentCell> cells, const FormatVersion version) {
    std::filesystem::path path = TestingOpenMW::currentTestDirPath() / ("version" + std::to_string(version) + ".esm");
    TestingOpenMW::ContentFile file(path, {}, version);
    for (const ContentCell& cell : cells) {
        file.add(cell);
    }
    return path;
}

CellReferences readFile(const std::filesystem::path& path) {
    CellReferencesBuilder builder;
    visitCells(path, [&](ESMReader& reader, const RefId& cell) { builder.read(reader, cell); });
    return std::move(builder).finish();
}

CellReferences read(
    const std::initializer_list<ContentCell> cells,
    const FormatVersion version = DefaultFormatVersion
) {
    return readFile(writeFile(cells, version));
}

/// All of a reference, as a tuple that tells which part differs.
auto spell(const CellRef& reference) {
    return std::tuple(
        reference.mRefNum, reference.mRefID, reference.mScale, reference.mOwner, reference.mGlobalVariable,
        reference.mSoul, reference.mFaction, reference.mFactionRank, reference.mChargeInt,
        reference.mChargeIntRemainder, reference.mEnchantmentCharge, reference.mCount, reference.mTeleport,
        reference.mDoorDest, reference.mDestCell, reference.mLockLevel, reference.mIsLocked, reference.mKey,
        reference.mTrap, reference.mReferenceBlocked, reference.mPos
    );
}

/// One reference for each field, whose every other one is what a file leaves out.
std::vector<TestingOpenMW::ContentReference> makeOneOfEachField() {
    std::vector<TestingOpenMW::ContentReference> references;
    const auto add = [&](auto&& change) {
        CellRef reference = makeContentReference(static_cast<std::uint32_t>(references.size()) + 1, "thing");
        change(reference);
        references.push_back({ .mReference = reference });
    };
    add([](CellRef&) {});
    add([](CellRef& reference) { reference.mScale = 1.5f; });
    add([](CellRef& reference) { reference.mPos = { { 1, 2, 3 }, { 4, 5, 6 } }; });
    add([](CellRef& reference) { reference.mOwner = named("owner"); });
    add([](CellRef& reference) { reference.mGlobalVariable = named("rent"); });
    add([](CellRef& reference) { reference.mSoul = named("soul"); });
    add([](CellRef& reference) { reference.mFaction = named("guild"); });
    add([](CellRef& reference) { reference.mFactionRank = 3; });
    add([](CellRef& reference) { reference.mChargeInt = 40; });
    add([](CellRef& reference) { reference.mEnchantmentCharge = 7.5f; });
    add([](CellRef& reference) { reference.mCount = 12; });
    add([](CellRef& reference) {
        reference.mTeleport = true;
        reference.mDoorDest = { { 6, 5, 4 }, { 3, 2, 1 } };
    });
    add([](CellRef& reference) {
        reference.mTeleport = true;
        reference.mDestCell = "Elsewhere";
    });
    add([](CellRef& reference) {
        reference.mIsLocked = true;
        reference.mLockLevel = 50;
    });
    add([](CellRef& reference) {
        reference.mIsLocked = true;
        reference.mKey = named("key");
    });
    add([](CellRef& reference) { reference.mTrap = named("trap"); });
    add([](CellRef& reference) { reference.mReferenceBlocked = 1; });
    return references;
}

/// **A reference comes out of the table as the file has it**, under the rules of an old file and of a new one, and one
/// with a field of its own shares no row with another.
TEST(CellReferencesTest, everyFieldComesBackAsRead) {
    for (const FormatVersion version : { DefaultFormatVersion, CurrentContentFormatVersion }) {
        SCOPED_TRACE(version);
        const std::filesystem::path path = writeFile({ makeRoom("room", makeOneOfEachField()) }, version);
        std::vector<CellRef> expected;
        visitCells(path, [&](ESMReader& reader, const RefId&) {
            CellRef reference;
            bool isDeleted = false;
            while (Cell::getNextRef(reader, reference, isDeleted)) {
                expected.push_back(reference);
            }
        });
        ASSERT_EQ(expected.size(), 17u);

        const CellReferences table = readFile(path);
        const std::span<const PlacedReference> placed = table.of(named("room"));
        ASSERT_EQ(placed.size(), expected.size());
        std::vector<std::uint32_t> rows;
        for (std::size_t i = 0; i < placed.size(); ++i) {
            EXPECT_EQ(spell(table.toCellRef(placed[i])), spell(expected[i])) << i;
            EXPECT_FALSE(table.extrasOf(placed[i]).mIsDeleted);
            rows.push_back(placed[i].mExtras);
        }
        // The first three have no field but those every reference has.
        EXPECT_THAT(std::span(rows).first(3), ElementsAre(0, 0, 0));
        std::ranges::sort(rows);
        const auto repeated = std::ranges::unique(rows);
        EXPECT_EQ(static_cast<std::size_t>(repeated.begin() - rows.begin()), rows.size() - 2);
    }
}

TEST(CellReferencesTest, equalExtrasShareARow) {
    CellRef owned = makeContentReference(1, "cup");
    owned.mOwner = named("owner");
    CellRef alsoOwned = makeContentReference(2, "plate");
    alsoOwned.mOwner = named("owner");
    CellRef othersOwn = makeContentReference(3, "cup");
    othersOwn.mOwner = named("other");
    const CellReferences table
        = read({ makeRoom("a", { { owned }, { othersOwn } }), makeRoom("b", { { alsoOwned } }) });
    EXPECT_EQ(table.of(named("a"))[0].mExtras, table.of(named("b"))[0].mExtras);
    EXPECT_NE(table.of(named("a"))[0].mExtras, table.of(named("a"))[1].mExtras);
}

/// **A cell's references stand in the order the files first put them there**: one written again keeps its place, one
/// renamed is another and comes behind, and those moved there come last, in the order they came.
TEST(CellReferencesTest, aCellKeepsTheOrderItWasFilledIn) {
    const RefId home = RefId::esm3ExteriorCell(0, 0);
    const RefId away = RefId::esm3ExteriorCell(1, 0);
    const auto one = [](const std::uint32_t index, const std::string_view name) {
        return TestingOpenMW::ContentReference{ .mReference = makeContentReference(index, name) };
    };
    const auto moved = [&](const std::uint32_t index, const RefId& to) {
        return TestingOpenMW::ContentReference{ .mReference = makeContentReference(index, "chair"), .mMovedTo = to };
    };
    const CellReferences table = read(
        { makeOutdoors({ 0, 0 }, { one(4, "chair"), one(1, "chair"), one(2, "chair") }),
            makeOutdoors({ 1, 0 }, { moved(9, home), moved(8, home) }),
            makeOutdoors({ 0, 0 }, { one(4, "stool"), one(1, "chair"), one(3, "chair"), moved(2, away) }),
            makeOutdoors({ 1, 0 }, { moved(7, home), moved(9, home), one(5, "chair") }) }
    );
    const auto numbersOf = [&](const RefId& cell) {
        std::vector<std::uint32_t> numbers;
        for (const PlacedReference& placed : table.of(cell)) {
            numbers.push_back(placed.mNumber.mIndex);
        }
        return numbers;
    };
    EXPECT_THAT(numbersOf(home), ElementsAre(1, 4, 3, 9, 8, 7));
    EXPECT_THAT(numbersOf(away), ElementsAre(5, 2));
}

/// **A name's count, its cells and the keys are of what stands**: what is deleted counts for none of them. A cell is
/// named once however many it holds, and those outdoors come first.
TEST(CellReferencesTest, whatStandsIsCounted) {
    CellRef door = makeContentReference(5, "door");
    door.mKey = named("key");
    door.mIsLocked = true;
    CellRef sameKey = makeContentReference(6, "door");
    sameKey.mKey = named("key");
    sameKey.mIsLocked = true;
    CellRef gone = makeContentReference(7, "door");
    gone.mKey = named("lost key");
    const CellReferences table = read(
        { makeRoom("room", { { makeContentReference(1, "chair") }, { door }, { sameKey }, { gone, true } }),
            makeOutdoors(
                { 1, 2 },
                { { makeContentReference(2, "chair") }, { makeContentReference(3, "chair") },
                    { makeContentReference(4, "rock"), true } }
            ) }
    );
    EXPECT_EQ(table.count(named("chair")), 3);
    EXPECT_THAT(table.cellsHolding(named("chair")), ElementsAre(RefId::esm3ExteriorCell(1, 2), named("room")));
    EXPECT_EQ(table.count(named("door")), 2);
    EXPECT_THAT(table.cellsHolding(named("door")), ElementsAre(named("room")));
    EXPECT_EQ(table.count(named("rock")), 0);
    EXPECT_THAT(table.cellsHolding(named("rock")), IsEmpty());
    EXPECT_THAT(table.keys(), ElementsAre(named("key")));
    EXPECT_THAT(table.of(named("no such room")), IsEmpty());
    EXPECT_EQ(table.of(named("room")).size(), 4u) << "the deleted one is kept, marked";
}

/// Three files: the second changes one of the first's and has an own 1, and the third moves one of the first's. The
/// number 2^12 and its neighbour differ above the first digit the sort takes, and 1 stands in two files.
TEST(CellReferencesTest, aNumberNamesItsCell) {
    const auto one = [](const std::uint32_t index, const bool isDeleted = false) {
        return TestingOpenMW::ContentReference{ .mReference = makeContentReference(index, "chair"),
            .mIsDeleted = isDeleted };
    };
    const RefId east = RefId::esm3ExteriorCell(1, 0);
    const RefId west = RefId::esm3ExteriorCell(-1, 0);
    const CellReferences table = read(
        { makeRoom("first", { one(4096), one(1), one(5, true) }), makeRoom("empty"),
            makeOutdoors({ 1, 0 }, { one(4097), one(2), one(70000) }),
            makeOutdoors({ -1, 0 }, { { .mReference = makeContentReference(3, "chair"), .mMovedTo = east } }) }
    );
    const auto cellOf = [&](const std::uint32_t index, const std::int32_t file = 0) -> std::optional<RefId> {
        const RefId* const cell = table.cellOf({ .mIndex = index, .mContentFile = file });
        return cell == nullptr ? std::nullopt : std::optional(*cell);
    };
    EXPECT_EQ(cellOf(1), named("first"));
    EXPECT_EQ(cellOf(4096), named("first"));
    EXPECT_EQ(cellOf(5), named("first")) << "a deleted one is the cell's still";
    EXPECT_EQ(cellOf(2), east);
    EXPECT_EQ(cellOf(4097), east);
    EXPECT_EQ(cellOf(70000), east);
    EXPECT_EQ(cellOf(3), east) << "where its file moved it, not " << west;
    EXPECT_EQ(cellOf(4), std::nullopt);
    EXPECT_EQ(cellOf(70001), std::nullopt);
    EXPECT_EQ(cellOf(1, 1), std::nullopt) << "another file's 1";
    EXPECT_EQ(cellOf(1, -1), std::nullopt) << "one the game made";
}

/// The builder answers the cells a record moves references into, which no file may record.
TEST(CellReferencesTest, readingNamesTheCellsMovedInto) {
    const std::filesystem::path path = writeFile(
        { makeOutdoors({ 0, 0 }, { { makeContentReference(1, "chair"), false, RefId::esm3ExteriorCell(3, 4) } }),
            makeOutdoors({ 1, 0 }, { { makeContentReference(2, "chair") } }) },
        DefaultFormatVersion
    );
    CellReferencesBuilder builder;
    std::vector<std::vector<RefId>> targets;
    visitCells(path, [&](ESMReader& reader, const RefId& cell) {
        const std::span<const RefId> named = builder.read(reader, cell);
        targets.emplace_back(named.begin(), named.end());
    });
    EXPECT_THAT(targets, ElementsAre(ElementsAre(RefId::esm3ExteriorCell(3, 4)), IsEmpty()));
}
} // namespace
} // namespace ESM
