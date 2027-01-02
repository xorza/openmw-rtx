#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/language/result.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/lockorder.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/disk/file.hpp>
#include <components/disk/filefigures.hpp>
#include <components/disk/filesystem.hpp>
#include <components/disk/use.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace Disk {
namespace {
std::optional<FileFigures> named(const std::vector<FileUse>& files, const std::string_view name) {
    const auto found = std::ranges::find(files, name, &FileUse::mName);
    return found == files.end() ? std::nullopt : std::optional(found->mFigures);
}

struct DiskReaderTest : testing::Test {
    FileSystem mDisk;
    DiskReader mReader{ mDisk };
    std::filesystem::path mFolder = TestingOpenMW::currentTestDirPath();

    void write(const std::string& name, const std::string& text) {
        ASSERT_TRUE(mDisk.writeWhole(mFolder / name, text, Platform::Durability::Whole).isOk());
    }

    void open(const std::string& name) { ASSERT_TRUE(mDisk.open(mFolder / name).isOk()); }
};

/// **A file's figures are what was done with it since the last reading**: ten bytes written; then opened twice, by a
/// read of four and of the last two, and read whole, which is sixteen bytes in three reads and 1.6 of its size.
TEST_F(DiskReaderTest, aFilesFiguresGrowWithWhatIsDoneWithIt) {
    write("ten", "0123456789");
    const DiskUse written = mReader.take();
    EXPECT_EQ(written.mFiles, 1u);
    EXPECT_EQ(written.mAll.mWrittenBytes, 10u);
    EXPECT_EQ(written.mAll.mOpens, 0u);
    EXPECT_TRUE(written.mMostRead.empty());

    {
        const Result<File, std::error_code> file = mDisk.open(mFolder / "ten");
        ASSERT_TRUE(file.isOk());
        std::array<std::byte, 4> into{};
        EXPECT_EQ(file.value().readAt(3, into).value(), 4u);
        EXPECT_EQ(file.value().readAt(8, into).value(), 2u);
        EXPECT_EQ(mReader.take().mOpenNow, 1u);
    }
    std::string whole;
    ASSERT_TRUE(mDisk.readWhole(mFolder / "ten", whole, Platform::sUnbounded).isOk());
    const DiskUse read = mReader.take();
    EXPECT_EQ(read.mAll.mWrittenBytes, 0u);
    EXPECT_EQ(read.mOpenNow, 0u);
    EXPECT_EQ(read.mOpenMost, 1u);
    const std::optional<FileFigures> ten = named(read.mMostRead, "ten");
    ASSERT_TRUE(ten.has_value());
    EXPECT_EQ(ten->mSize, 10u);
    EXPECT_EQ(ten->mOpens, 0u) << "read whole, which opens nothing to keep";
    EXPECT_EQ(ten->mReads, 1u);
    EXPECT_EQ(ten->mReadBytes, 10u);

    EXPECT_EQ(mReader.take().mFiles, 0u);
}

/// **A file named is one of the most**: of twelve opened, each once more than the one before, the ten opened the most,
/// and none that was opened once.
TEST_F(DiskReaderTest, theFilesOpenedTheMostAreNamed) {
    for (std::size_t file = 0; file < 12; ++file) {
        const std::string name = std::to_string(file);
        write(name, name);
        for (std::size_t time = 0; time < file; ++time) {
            open(name);
        }
    }
    const DiskUse use = mReader.take();
    EXPECT_EQ(use.mAll.mOpens, 66u);
    ASSERT_EQ(use.mOpenedAgain.size(), DiskUse::sNamedMost);
    EXPECT_EQ(use.mOpenedAgain.front().mName, "11");
    EXPECT_EQ(use.mOpenedAgain.back().mName, "2");

    open("3");
    EXPECT_TRUE(mReader.take().mOpenedAgain.empty());
}

/// **What is not there is no failure, and everything else the system refuses is**, under the name of what refused it: a
/// folder that holds something is not removed.
TEST_F(DiskReaderTest, whatIsNotThereIsToldFromWhatIsRefused) {
    EXPECT_FALSE(mDisk.open(mFolder / "none").isOk());
    EXPECT_FALSE(mDisk.exists(mFolder / "none"));
    EXPECT_FALSE(mDisk.stat(mFolder / "none").isOk());
    std::string into;
    EXPECT_FALSE(mDisk.readWhole(mFolder / "none", into, Platform::sUnbounded).isOk());
    write("large", "0123456789");
    EXPECT_FALSE(mDisk.readWhole(mFolder / "large", into, 9).isOk());
    const DiskUse absent = mReader.take();
    EXPECT_EQ(absent.mNotThere, 4u);
    EXPECT_EQ(absent.mFailures, 0u) << "a file over its bound is no fault of the disk";

    ASSERT_TRUE(mDisk.makeFolders(mFolder / "full").isOk());
    write("full/file", "1");
    EXPECT_FALSE(mDisk.remove(mFolder / "full").isOk());
    const DiskUse refused = mReader.take();
    EXPECT_EQ(refused.mNotThere, 0u);
    EXPECT_EQ(refused.mFailures, 1u);
    ASSERT_EQ(refused.mRefused.size(), 1u);
    EXPECT_EQ(refused.mRefused.front().mName, "full");
    EXPECT_EQ(refused.mRefused.front().mFigures.mFailures, 1u);
}

/// **Each call is noted to the thread that made it**, with the bytes it moved.
TEST_F(DiskReaderTest, aCallIsNotedToItsThread) {
    write("ten", "0123456789");
    Common::RoleTallies tallies;
    {
        Common::LockOrder order;
        const Common::ThreadVitals vitals("test", 1, tallies, { order });
        const Result<File, std::error_code> file = mDisk.open(mFolder / "ten");
        ASSERT_TRUE(file.isOk());
        std::array<std::byte, 4> into{};
        EXPECT_EQ(file.value().readAt(0, into).value(), 4u);
        EXPECT_EQ(file.value().readAt(4, into).value(), 4u);
    }
    std::vector<Common::Tallied> rows;
    tallies.read(rows);
    const auto of = [&](const Common::Label label) {
        return std::ranges::find_if(rows, [&](const Common::Tallied& row) {
            return row.mDoing == Common::Doing::Call && row.mLabel == label;
        });
    };
    ASSERT_NE(of("open"), rows.end());
    EXPECT_EQ(of("open")->mTally.mCount, 1u);
    ASSERT_NE(of("read"), rows.end());
    EXPECT_EQ(of("read")->mTally.mCount, 2u);
    EXPECT_EQ(of("read")->mTally.mBytes, 8u);
}

/// **The lines name what was read and opened the most**, 3 MB of a file of 2 MB being 1.50 of its size.
TEST(DiskUseTest, theLinesNameTheMost) {
    constexpr std::uint64_t megabyte = 1024 * 1024;
    const FileFigures read{ .mSize = 2 * megabyte, .mOpens = 2, .mReads = 7, .mReadBytes = 3 * megabyte };
    const DiskUse use{ .mFiles = 1,
        .mAll = read,
        .mNotThere = 4,
        .mFailures = 0,
        .mOpenNow = 1,
        .mOpenMost = 2,
        .mMostRead = { { .mName = "a.bsa", .mFigures = read }, { .mName = "b.bsa", .mFigures = read } },
        .mOpenedAgain = { { .mName = "a.bsa", .mFigures = read } },
        .mRefused = {} };
    EXPECT_EQ(
        use.describe(1),
        "Files: 1 met, 2 opens, read for 3.0 MB in 7 reads, 0.0 of it from the drive; 0.0 MB written; 4 asked for "
        "and not there; 1 open, 2 at the most\n"
        "Read the most: \"a.bsa\" 3.0 MB in 7 reads, 1.50 of its size\n"
        "Opened again: \"a.bsa\" 2 times"
    );
    EXPECT_EQ(DiskUse{}.describe(1), "");
}
} // namespace
} // namespace Disk
