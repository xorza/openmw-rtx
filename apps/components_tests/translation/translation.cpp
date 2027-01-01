#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <components/disk/filesystem.hpp>
#include <components/files/collections.hpp>
#include <components/testing/util.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/translation/translation.hpp>

namespace Translation {
namespace {
struct TranslationTest : testing::Test {
    TranslationTest() {
        std::filesystem::remove_all(mFolder);
        std::filesystem::create_directories(mData);
        write(mData / "Morrowind.esm", "");
    }

    static void write(const std::filesystem::path& path, std::string_view bytes) {
        std::ofstream(path, std::ios::binary) << bytes;
    }

    Storage load() {
        Storage storage;
        storage.setEncoder(&mEncoder);
        storage.loadTranslationData(mDisk, Files::Collections(mDisk, { mData }), "Morrowind.esm");
        return storage;
    }

    const std::filesystem::path mFolder = TestingOpenMW::outputDir() / "translation";
    const std::filesystem::path mData = mFolder / "Data Files";
    Disk::FileSystem mDisk;
    ToUTF8::Utf8Encoder mEncoder{ ToUTF8::WINDOWS_1252 };
};

/// **The names beside the content file are read, each line a name and what it is translated to**, whichever way the
/// lines end.
TEST_F(TranslationTest, theNamesBesideTheContentFileAreRead) {
    write(mData / "Morrowind.cel", "Balmora\tStadt\r\nVivec\tInsel\n");
    const Storage storage = load();
    EXPECT_EQ(storage.translateCellName("Balmora"), "Stadt");
    EXPECT_EQ(storage.translateCellName("Vivec"), "Insel");
    EXPECT_EQ(storage.translateCellName("Ald-ruhn"), "Ald-ruhn");
}

/// **The first Russian release's names stand one folder above the content, under a name of any case.** One cell: the
/// count, the offsets 12 and 14 of its two names, and the names.
TEST_F(TranslationTest, theBinaryNamesAreFoundAFolderAboveTheContent) {
    using namespace std::string_view_literals;
    write(mFolder / "CellData.BIN", "\1\0\0\0\14\0\0\0\16\0\0\0a\0b\0"sv);
    EXPECT_EQ(load().translateCellName("a"), "b");
}
} // namespace
} // namespace Translation
