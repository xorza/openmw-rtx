#include <algorithm>
#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/language/result.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/file.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace Disk {
namespace {
using Kind = Entry::Kind;

/// A name, what stands there, and whether it is a link.
using Row = std::tuple<std::string, Kind, bool>;

Row rowOf(const Entry& entry) {
    return { Files::pathToUnicodeString(entry.mPath.filename()), entry.mKind, entry.mIsLink };
}

struct DiskFileSystemTest : testing::Test {
    FileSystem mDisk;
    std::filesystem::path mFolder = TestingOpenMW::currentTestDirPath();

    void write(const std::string& name, const std::string& text) {
        ASSERT_TRUE(mDisk.writeWhole(mFolder / name, text, Platform::Durability::Whole).isOk());
    }

    std::string readAll(const std::string& name) {
        std::string text;
        return mDisk.readWhole(mFolder / name, text, Platform::sUnbounded).isOk() ? text : "unread";
    }
};

/// **A folder lists its entries by what they are**, and one path asked alone answers as its listing does.
TEST_F(DiskFileSystemTest, aFolderListsItsEntriesByWhatTheyAre) {
    write("file", "1");
    ASSERT_TRUE(mDisk.makeFolders(mFolder / "folder" / "inner").isOk());

    const Result<std::vector<Entry>, std::error_code> listed = mDisk.list(mFolder);
    ASSERT_TRUE(listed.isOk());
    std::vector<Row> rows;
    for (const Entry& entry : listed.value()) {
        EXPECT_EQ(rowOf(entry), rowOf(mDisk.entryAt(entry.mPath)));
        rows.push_back(rowOf(entry));
    }
    std::ranges::sort(rows);
    EXPECT_EQ(rows, (std::vector<Row>{ { "file", Kind::File, false }, { "folder", Kind::Folder, false } }));

    EXPECT_EQ(mDisk.entryAt(mFolder / "none").mKind, Kind::None);
    EXPECT_TRUE(mDisk.exists(mFolder / "file"));
    EXPECT_FALSE(mDisk.exists(mFolder / "none"));
    EXPECT_EQ(mDisk.list(mFolder / "none").error(), std::errc::no_such_file_or_directory);
}

/// **A file is read by position**, short only at its end, and one that is not there answers the system's error.
TEST_F(DiskFileSystemTest, aFileIsReadByPosition) {
    write("ten", "0123456789");
    const Result<File, std::error_code> file = mDisk.open(mFolder / "ten");
    ASSERT_TRUE(file.isOk());
    EXPECT_EQ(file.value().size().value(), 10u);

    std::array<char, 4> into{};
    EXPECT_EQ(file.value().readAt(3, std::as_writable_bytes(std::span(into))).value(), 4u);
    EXPECT_EQ(std::string(into.data(), 4), "3456");
    EXPECT_EQ(file.value().readAt(8, std::as_writable_bytes(std::span(into))).value(), 2u);
    EXPECT_EQ(std::string(into.data(), 2), "89");

    EXPECT_EQ(mDisk.open(mFolder / "none").error(), std::errc::no_such_file_or_directory);
}

/// **What moves, links and removes says whether it did**: a link is the file under a second name, which stands after
/// the first is gone; a remove tells what it removed from nothing there; and a tree that is not there is gone already.
TEST_F(DiskFileSystemTest, whatMovesLinksAndRemovesSaysWhetherItDid) {
    write("one", "1");
    ASSERT_TRUE(mDisk.link(mFolder / "one", mFolder / "second").isOk());
    EXPECT_EQ(mDisk.link(mFolder / "one", mFolder / "second").error(), std::errc::file_exists);
    EXPECT_TRUE(mDisk.remove(mFolder / "one").value());
    EXPECT_FALSE(mDisk.remove(mFolder / "one").value());
    EXPECT_EQ(readAll("second"), "1");

    ASSERT_TRUE(mDisk.rename(mFolder / "second", mFolder / "third").isOk());
    EXPECT_EQ(readAll("second"), "unread");
    EXPECT_EQ(readAll("third"), "1");
    EXPECT_EQ(mDisk.rename(mFolder / "none", mFolder / "fourth").error(), std::errc::no_such_file_or_directory);

    ASSERT_TRUE(mDisk.makeFolders(mFolder / "tree" / "inner").isOk());
    write("tree/inner/file", "1");
    EXPECT_FALSE(mDisk.remove(mFolder / "tree").isOk()) << "a folder that holds something";
    EXPECT_TRUE(mDisk.removeTree(mFolder / "tree").isOk());
    EXPECT_FALSE(mDisk.exists(mFolder / "tree"));
    EXPECT_TRUE(mDisk.removeTree(mFolder / "tree").isOk());
}

/// **A text's lines end in `\n` alone, whichever system wrote it**, and a `\r` that ends none is the text's. One that
/// is not there says so.
TEST_F(DiskFileSystemTest, aTextIsReadWithItsLinesEndedOneWay) {
    write("text", "one\r\ntwo\nthree\r\n");
    EXPECT_EQ(mDisk.readText(mFolder / "text").value(), "one\ntwo\nthree\n");
    write("within", "a\rb\r\r\n\r");
    EXPECT_EQ(mDisk.readText(mFolder / "within").value(), "a\rb\r\n\r");
    write("empty", "");
    EXPECT_EQ(mDisk.readText(mFolder / "empty").value(), "");
    EXPECT_EQ(mDisk.readText(mFolder / "none").error().mFailure, Platform::IoFailure::NotFound);
}
} // namespace
} // namespace Disk
