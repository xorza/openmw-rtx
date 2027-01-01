#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <apps/openmw/mwclass/misc.hpp>
#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadclas.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadrace.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>

#include "testcontent.hpp"

namespace MWWorld {
namespace {
using TestingOpenMW::ContentCell;
using TestingOpenMW::ContentReference;
using TestingOpenMW::makeOutdoors;
using TestingOpenMW::makeRoom;

/// Which file wrote a reference shows in how far east it stands.
constexpr float sStep = 10;

/// A reference the first file made, as file `by` writes it.
ContentReference write(const std::uint32_t index, const std::string_view id, const std::int32_t by = 0) {
    ESM::CellRef reference = TestingOpenMW::makeContentReference(index, id, by == 0 ? 0 : 1);
    reference.mPos.pos[0] = sStep * static_cast<float>(by);
    return { .mReference = reference };
}

ContentReference erase(const std::uint32_t index, const std::string_view id, const std::int32_t by) {
    ContentReference reference = write(index, id, by);
    reference.mIsDeleted = true;
    return reference;
}

ContentReference move(
    const std::uint32_t index,
    const std::string_view id,
    const std::int32_t by,
    const ESM::RefId& target
) {
    ContentReference reference = write(index, id, by);
    reference.mMovedTo = target;
    return reference;
}

ContentReference moveAndErase(
    const std::uint32_t index,
    const std::string_view id,
    const std::int32_t by,
    const ESM::RefId& target
) {
    ContentReference reference = move(index, id, by, target);
    reference.mIsDeleted = true;
    return reference;
}

ContentReference ofUnlistedMaster(const std::uint32_t index, const std::string_view id) {
    return { .mReference = TestingOpenMW::makeContentReference(index, id, 5) };
}

/// What stands in a cell: its number, its name, and the file that placed it.
struct Standing {
    std::uint32_t mIndex = 0;
    std::string mName;
    std::int32_t mBy = 0;

    auto operator<=>(const Standing&) const = default;
};

std::ostream& operator<<(std::ostream& stream, const Standing& standing) {
    return stream << standing.mIndex << ' ' << standing.mName << " of file " << standing.mBy;
}

struct Case {
    std::string_view mName;
    std::vector<std::vector<ContentCell>> mPlugins; // the first is file 1, over the base, which is file 0
    std::map<ESM::RefId, std::vector<Standing>> mStanding;
};

const glm::ivec2 sHome{ 0, 0 };
const glm::ivec2 sNext{ 1, 0 };
const glm::ivec2 sFar{ 2, 0 };
const ESM::RefId sIntoNext = ESM::RefId::esm3ExteriorCell(1, 0);
const ESM::RefId sIntoFar = ESM::RefId::esm3ExteriorCell(2, 0);
const ESM::RefId sIntoUnrecorded = ESM::RefId::esm3ExteriorCell(7, -7);
const ESM::RefId sIntoRoom = ESM::RefId::stringRefId("room");

/// The base places chair 1 and stool 2 in (0, 0), and records (1, 0), (2, 0) and a room empty.
std::vector<Case> makeCases() {
    const ESM::RefId home = ESM::RefId::esm3ExteriorCell(0, 0);
    const Standing chair{ .mIndex = 1, .mName = "chair" };
    const Standing stool{ .mIndex = 2, .mName = "stool" };
    const auto chairBy = [](const std::int32_t file) { return Standing{ .mIndex = 1, .mName = "chair", .mBy = file }; };
    return {
        { "untouched", {}, { { home, { chair, stool } }, { sIntoNext, {} } } },
        { "edited", { { makeOutdoors(sHome, { write(1, "chair", 1) }) } }, { { home, { chairBy(1), stool } } } },
        { "edited twice",
            { { makeOutdoors(sHome, { write(1, "chair", 1) }) }, { makeOutdoors(sHome, { write(1, "chair", 2) }) } },
            { { home, { chairBy(2), stool } } } },
        { "renamed", { { makeOutdoors(sHome, { write(1, "stool", 1) }) } },
            { { home, { { .mIndex = 1, .mName = "stool", .mBy = 1 }, stool } } } },
        { "made another kind", { { makeOutdoors(sHome, { write(1, "cup", 1) }) } },
            { { home, { { .mIndex = 1, .mName = "cup", .mBy = 1 }, stool } } } },
        { "deleted", { { makeOutdoors(sHome, { erase(1, "chair", 1) }) } }, { { home, { stool } } } },
        { "deleted and written again",
            { { makeOutdoors(sHome, { erase(1, "chair", 1) }) }, { makeOutdoors(sHome, { write(1, "chair", 2) }) } },
            { { home, { chairBy(2), stool } } } },
        { "moved", { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoNext) }) } },
            { { home, { stool } }, { sIntoNext, { chairBy(1) } } } },
        { "moved twice",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoNext) }) },
                { makeOutdoors(sHome, { move(1, "chair", 2, sIntoFar) }) } },
            { { home, { stool } }, { sIntoNext, {} }, { sIntoFar, { chairBy(2) } } } },
        { "moved twice to one cell",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoNext) }) },
                { makeOutdoors(sHome, { move(1, "chair", 2, sIntoNext) }) } },
            { { home, { stool } }, { sIntoNext, { chairBy(2) } } } },
        { "moved, and then written in the cell it left",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoNext) }) },
                { makeOutdoors(sHome, { write(1, "chair", 2) }) } },
            { { home, { stool } }, { sIntoNext, { chairBy(1) } } } },
        { "moved, and then written in the cell it stands in",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoNext) }) },
                { makeOutdoors(sNext, { write(1, "chair", 2) }) } },
            { { home, { stool } }, { sIntoNext, { chairBy(1) } } } },
        { "moved and deleted", { { makeOutdoors(sHome, { moveAndErase(1, "chair", 1, sIntoNext) }) } },
            { { home, { stool } }, { sIntoNext, {} } } },
        { "moved where no file records a cell", { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoUnrecorded) }) } },
            { { home, { stool } }, { sIntoUnrecorded, { chairBy(1) } } } },
        { "moved into a room", { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoRoom), write(2, "stool", 1) }) } },
            { { home, { { .mIndex = 2, .mName = "stool", .mBy = 1 } } }, { sIntoRoom, { chairBy(1) } } } },
        { "moved on from the cell it was moved into",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoRoom) }) },
                { makeRoom("room", { move(1, "chair", 2, sIntoNext) }) } },
            { { home, { stool } }, { sIntoRoom, {} }, { sIntoNext, { chairBy(2) } } } },
        { "moved and moved back",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sIntoNext) }) },
                { makeOutdoors(sNext, { move(1, "chair", 2, home) }) } },
            { { home, { chairBy(2), stool } }, { sIntoNext, {} } } },
        { "of a master the file does not list",
            { { makeOutdoors(sHome, { ofUnlistedMaster(1, "chair"), write(2, "stool", 1) }) } },
            { { home, { chair, { .mIndex = 2, .mName = "stool", .mBy = 1 } } } } },
    };
}

template <class Record>
Record makeRecord(const std::string_view id) {
    Record record;
    record.blank();
    record.mId = ESM::RefId::stringRefId(id);
    return record;
}

class ContentReferencesTest : public testing::Test {
protected:
    ContentReferencesTest() {
        MWClass::Static::registerSelf();
        MWClass::Miscellaneous::registerSelf();
    }

    static void writeBase(const std::filesystem::path& path) {
        TestingOpenMW::ContentFile file(path);
        file.add(makeRecord<ESM::Class>("class"));
        file.add(makeRecord<ESM::Race>("race"));
        file.add(makeRecord<ESM::Static>("chair"));
        file.add(makeRecord<ESM::Static>("stool"));
        file.add(makeRecord<ESM::Miscellaneous>("cup"));
        file.add(makeOutdoors(sHome, { write(1, "chair"), write(2, "stool") }));
        file.add(makeOutdoors(sNext));
        file.add(makeOutdoors(sFar));
        file.add(makeRoom("room"));
    }

    /// The base and `plugins` over it, read and counted.
    static void read(
        Testing::TestContent& content,
        const std::string_view name,
        const std::vector<std::vector<ContentCell>>& plugins
    ) {
        const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / name;
        std::filesystem::create_directories(folder);
        writeBase(folder / "base.esm");
        content.read(folder / "base.esm");
        for (std::size_t i = 0; i < plugins.size(); ++i) {
            const std::filesystem::path path = folder / ("plugin" + std::to_string(i) + ".esp");
            {
                TestingOpenMW::ContentFile file(path, { "base.esm" });
                for (const ContentCell& cell : plugins[i]) {
                    file.add(cell);
                }
            }
            content.read(path);
        }
        content.finish();
        content.mStore.validateRecords();
    }

    static std::vector<Standing> getStanding(Testing::TestContent& content, const ESM::Cell& record) {
        CellStore cell(Cell(record), content.mStore);
        cell.load();
        std::vector<Standing> standing;
        cell.forEach([&](const Ptr& ptr) {
            const CellRef& reference = ptr.getCellRef();
            standing.push_back(
                { .mIndex = reference.getRefNum().mIndex,
                    .mName = reference.getRefId().getRefIdString(),
                    .mBy = static_cast<std::int32_t>(reference.getPosition().pos[0] / sStep) }
            );
            return true;
        });
        std::ranges::sort(standing);
        return standing;
    }
};

/// **The last file to write a reference decides it, and a moved one stands where the last move put it.** The counts
/// are of what stands.
TEST_F(ContentReferencesTest, theLastFileDecides) {
    for (const Case& item : makeCases()) {
        SCOPED_TRACE(item.mName);
        Testing::TestContent content;
        read(content, item.mName, item.mPlugins);

        std::map<std::string, std::int32_t> counts{ { "chair", 0 }, { "stool", 0 }, { "cup", 0 } };
        for (const auto& [at, expected] : item.mStanding) {
            SCOPED_TRACE(at);
            const ESM::Cell* const record = content.mStore.get<ESM::Cell>().search(at);
            ASSERT_NE(record, nullptr);
            EXPECT_EQ(getStanding(content, *record), expected);
            for (const Standing& standing : expected) {
                ++counts[standing.mName];
            }
        }
        for (const auto& [name, count] : counts) {
            EXPECT_EQ(content.mStore.getReferences().count(ESM::RefId::stringRefId(name)), count) << name;
        }
    }
}
} // namespace
} // namespace MWWorld
