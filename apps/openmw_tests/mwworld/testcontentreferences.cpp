#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <utility>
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
    const glm::ivec2& target
) {
    ContentReference reference = write(index, id, by);
    reference.mMovedTo = target;
    return reference;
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

using CellAt = std::pair<std::int32_t, std::int32_t>;

struct Case {
    std::string_view mName;
    std::vector<std::vector<ContentCell>> mPlugins; // the first is file 1, over the base, which is file 0
    std::map<CellAt, std::vector<Standing>> mStanding;
};

const glm::ivec2 sHome{ 0, 0 };
const glm::ivec2 sNext{ 1, 0 };
const glm::ivec2 sFar{ 2, 0 };

/// The base places chair 1 and stool 2 in (0, 0), and records (1, 0) and (2, 0) empty.
std::vector<Case> makeCases() {
    const Standing chair{ .mIndex = 1, .mName = "chair" };
    const Standing stool{ .mIndex = 2, .mName = "stool" };
    const auto chairBy = [](const std::int32_t file) { return Standing{ .mIndex = 1, .mName = "chair", .mBy = file }; };
    return {
        { "untouched", {}, { { { 0, 0 }, { chair, stool } }, { { 1, 0 }, {} } } },
        { "edited", { { makeOutdoors(sHome, { write(1, "chair", 1) }) } }, { { { 0, 0 }, { chairBy(1), stool } } } },
        { "edited twice",
            { { makeOutdoors(sHome, { write(1, "chair", 1) }) }, { makeOutdoors(sHome, { write(1, "chair", 2) }) } },
            { { { 0, 0 }, { chairBy(2), stool } } } },
        { "renamed", { { makeOutdoors(sHome, { write(1, "stool", 1) }) } },
            { { { 0, 0 }, { { .mIndex = 1, .mName = "stool", .mBy = 1 }, stool } } } },
        { "made another kind", { { makeOutdoors(sHome, { write(1, "cup", 1) }) } },
            { { { 0, 0 }, { { .mIndex = 1, .mName = "cup", .mBy = 1 }, stool } } } },
        { "deleted", { { makeOutdoors(sHome, { erase(1, "chair", 1) }) } }, { { { 0, 0 }, { stool } } } },
        { "deleted and written again",
            { { makeOutdoors(sHome, { erase(1, "chair", 1) }) }, { makeOutdoors(sHome, { write(1, "chair", 2) }) } },
            { { { 0, 0 }, { chairBy(2), stool } } } },
        { "moved", { { makeOutdoors(sHome, { move(1, "chair", 1, sNext) }) } },
            { { { 0, 0 }, { stool } }, { { 1, 0 }, { chairBy(1) } } } },
        { "moved twice",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sNext) }) },
                { makeOutdoors(sHome, { move(1, "chair", 2, sFar) }) } },
            { { { 0, 0 }, { stool } }, { { 1, 0 }, {} }, { { 2, 0 }, { chairBy(2) } } } },
        { "moved twice to one cell",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sNext) }) },
                { makeOutdoors(sHome, { move(1, "chair", 2, sNext) }) } },
            { { { 0, 0 }, { stool } }, { { 1, 0 }, { chairBy(2) } } } },
        { "moved, and then written in the cell it left",
            { { makeOutdoors(sHome, { move(1, "chair", 1, sNext) }) },
                { makeOutdoors(sHome, { write(1, "chair", 2) }) } },
            { { { 0, 0 }, { stool } }, { { 1, 0 }, { chairBy(1) } } } },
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
        content.mStore.setUp();
        content.mStore.validateRecords(content.mReaders, nullptr);
    }

    static std::vector<Standing> getStanding(Testing::TestContent& content, const ESM::Cell& record) {
        CellStore cell(Cell(record), content.mStore, content.mReaders);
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
            SCOPED_TRACE(testing::Message() << at.first << ", " << at.second);
            const ESM::Cell* const record = content.mStore.get<ESM::Cell>().search(at.first, at.second);
            ASSERT_NE(record, nullptr);
            EXPECT_EQ(getStanding(content, *record), expected);
            for (const Standing& standing : expected) {
                ++counts[standing.mName];
            }
        }
        for (const auto& [name, count] : counts) {
            EXPECT_EQ(content.mStore.getRefCount(ESM::RefId::stringRefId(name)), count) << name;
        }
    }
}
} // namespace
} // namespace MWWorld
