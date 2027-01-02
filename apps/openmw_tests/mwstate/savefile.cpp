#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>

#include <apps/openmw/mwstate/savefile.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/savedgame.hpp>
#include <components/testing/util.hpp>

namespace MWState {
namespace {
/// A save of a profile and two records behind it, eight bytes of text each.
std::string makeSave(const ESM::FormatVersion version = ESM::CurrentSaveGameFormatVersion) {
    const std::filesystem::path path = TestingOpenMW::outputFilePath("whole.omwsave");
    {
        std::ofstream stream(path, std::ios::binary);
        ESM::ESMWriter writer;
        writer.setFormatVersion(version);
        writer.save(stream);
        ESM::SavedGame profile;
        profile.mPlayerName = "Nerevar";
        profile.mTimePlayed = 12.5;
        writer.startRecord(ESM::REC_SAVE);
        profile.save(writer);
        writer.endRecord(ESM::REC_SAVE);
        for (const char* const text : { "first...", "second.." }) {
            writer.startRecord(ESM::REC_INPU);
            writer.writeHNString("TEXT", text);
            writer.endRecord(ESM::REC_INPU);
        }
        writer.close();
    }
    std::ifstream stream(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(stream), {});
}

std::filesystem::path write(const std::string& bytes) {
    const std::filesystem::path path = TestingOpenMW::outputFilePath("save.omwsave");
    std::ofstream(path, std::ios::binary) << bytes;
    return path;
}

TEST(SaveFileTest, aWholeSaveIsReadFromTheRecordBehindItsProfile) {
    Disk::FileSystem disk;
    ESM::ESMReader reader;
    const ESM::SavedGame profile = openSave(disk, reader, write(makeSave()));
    EXPECT_EQ(profile.mPlayerName, "Nerevar");
    EXPECT_EQ(profile.mTimePlayed, 12.5);

    ASSERT_TRUE(reader.hasMoreRecs());
    EXPECT_EQ(reader.getRecName(), ESM::REC_INPU);
    reader.getRecHeader();
    EXPECT_EQ(reader.getHNString("TEXT"), "first...");
    EXPECT_EQ(reader.getRecName(), ESM::REC_INPU);
    reader.getRecHeader();
    EXPECT_EQ(reader.getHNString("TEXT"), "second..");
    EXPECT_FALSE(reader.hasMoreRecs());
}

TEST(SaveFileTest, aSaveCutShortIsRefused) {
    Disk::FileSystem disk;
    const std::string whole = makeSave();
    // In the last record's text, in its header, and in the profile.
    for (const std::size_t length : { whole.size() - 1, whole.find("second..") - 12, whole.find("Nerevar") + 3 }) {
        SCOPED_TRACE(length);
        ESM::ESMReader reader;
        EXPECT_THROW(openSave(disk, reader, write(whole.substr(0, length))), std::runtime_error);
    }
}

TEST(SaveFileTest, aFormatThisBuildDoesNotReadIsNamed) {
    Disk::FileSystem disk;
    ESM::ESMReader tooNew;
    EXPECT_THROW(
        openSave(disk, tooNew, write(makeSave(ESM::CurrentSaveGameFormatVersion + 1))), SaveVersionTooNewError
    );
    try {
        ESM::ESMReader tooOld;
        openSave(disk, tooOld, write(makeSave(ESM::MinSupportedSaveGameFormatVersion - 1)));
        FAIL() << "a save too old was opened";
    } catch (const SaveVersionTooOldError& error) {
        EXPECT_EQ(error.getFormatVersion(), ESM::MinSupportedSaveGameFormatVersion - 1);
    }
}

TEST(SaveFileTest, whatIsNoSaveIsRefused) {
    Disk::FileSystem disk;
    const std::filesystem::path path = TestingOpenMW::outputFilePath("content.esp");
    {
        std::ofstream stream(path, std::ios::binary);
        ESM::ESMWriter writer;
        writer.setFormatVersion(ESM::CurrentSaveGameFormatVersion);
        writer.save(stream);
        writer.startRecord(ESM::REC_INPU);
        writer.writeHNString("TEXT", "text");
        writer.endRecord(ESM::REC_INPU);
        writer.close();
    }
    ESM::ESMReader reader;
    EXPECT_THROW(openSave(disk, reader, path), std::runtime_error);
    ESM::ESMReader missing;
    EXPECT_ANY_THROW(openSave(disk, missing, TestingOpenMW::outputFilePath("no such file")));
}
} // namespace
} // namespace MWState
