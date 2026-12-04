#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <components/files/conversion.hpp>
#include <components/platform/folder.hpp>
#include <components/testing/util.hpp>

namespace
{
    /// **A folder is listed whole, and a folder that cannot be listed is nothing**: two files and a
    /// folder come back, each once, and the listing can be acted on, every entry removed, without an
    /// iterator to keep step with. A path that is no folder lists nothing rather than throwing.
    TEST(PlatformFolderTest, aFolderIsListedWholeAndAMissingOneIsNothing)
    {
        const std::filesystem::path folder = std::filesystem::temp_directory_path()
            / ("openmw-folder-" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder / "inner");
        std::ofstream(folder / "one") << "1";
        std::ofstream(folder / "two") << "2";

        const std::optional<std::vector<std::filesystem::directory_entry>> listed = Platform::listFolder(folder);
        ASSERT_TRUE(listed.has_value());
        std::vector<std::string> names;
        for (const std::filesystem::directory_entry& entry : *listed)
            names.push_back(Files::pathToUnicodeString(entry.path().filename()));
        std::ranges::sort(names);
        EXPECT_EQ(names, (std::vector<std::string>{ "inner", "one", "two" }));

        for (const std::filesystem::directory_entry& entry : *listed)
            std::filesystem::remove_all(entry.path());
        EXPECT_EQ(Platform::listFolder(folder)->size(), 0u);

        std::filesystem::remove(folder);
        EXPECT_FALSE(Platform::listFolder(folder).has_value());
    }

    /// **A folder is removed a bounded step at a time**: five files in one folder, two in another and one beside
    /// them, 8 files and 3 folders with the one asked, 11 removals. Three at a step take four steps, 3 + 3 + 3 + 2,
    /// each removing as many as it may whatever order the system lists in, and the last alone answers that the
    /// folder is gone. A step at a folder that is not there answers gone and removes nothing; a step of more than
    /// the tree holds takes it whole.
    TEST(PlatformFolderTest, aFolderIsRemovedABoundedStepAtATime)
    {
        const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "tree";
        const auto plant = [&] {
            std::filesystem::create_directories(folder / "five");
            std::filesystem::create_directories(folder / "two");
            for (const char* const name : { "five/a", "five/b", "five/c", "five/d", "five/e", "two/a", "two/b", "top" })
                std::ofstream(folder / name) << "1";
        };

        plant();
        std::uint32_t files = 0;
        std::uint32_t folders = 0;
        for (const std::uint32_t expected : { 3u, 3u, 3u })
        {
            const Platform::RemovedSome removed = Platform::removeSome(folder, 3);
            EXPECT_EQ(removed.mFiles + removed.mFolders, expected);
            EXPECT_FALSE(removed.mGone);
            files += removed.mFiles;
            folders += removed.mFolders;
        }
        const Platform::RemovedSome last = Platform::removeSome(folder, 3);
        EXPECT_EQ(last.mFiles + last.mFolders, 2u);
        EXPECT_TRUE(last.mGone);
        EXPECT_EQ(files + last.mFiles, 8u);
        EXPECT_EQ(folders + last.mFolders, 3u);
        EXPECT_FALSE(std::filesystem::exists(folder));

        const Platform::RemovedSome missing = Platform::removeSome(folder, 3);
        EXPECT_TRUE(missing.mGone);
        EXPECT_EQ(missing.mFiles + missing.mFolders, 0u);

        plant();
        const Platform::RemovedSome whole = Platform::removeSome(folder, 12);
        EXPECT_EQ(whole.mFiles, 8u);
        EXPECT_EQ(whole.mFolders, 3u);
        EXPECT_TRUE(whole.mGone);

        // **A step as long as the tree leaves the folder for the next**: a listing as long as was asked may have
        // left entries unlisted, so the eleventh removal is the folder's only where the step had room for a twelfth.
        plant();
        const Platform::RemovedSome exact = Platform::removeSome(folder, 10);
        EXPECT_EQ(exact.mFiles, 8u);
        EXPECT_EQ(exact.mFolders, 2u);
        EXPECT_FALSE(exact.mGone);
        EXPECT_TRUE(Platform::removeSome(folder, 1).mGone);

        // **Sixteen folders deep and no deeper**: a chain of fifteen under the one asked goes whole, 16 folders; one
        // of sixteen keeps its last, which the step does not open, and with it every folder that one stands in.
        const auto chain = [&](const std::uint32_t under) {
            std::filesystem::path deepest = folder;
            for (std::uint32_t at = 0; at < under; ++at)
                deepest /= "d";
            std::filesystem::create_directories(deepest);
        };
        ASSERT_EQ(Platform::sRemoveDepthMost, 16u);
        chain(15);
        const Platform::RemovedSome reached = Platform::removeSome(folder, 100);
        EXPECT_EQ(reached.mFolders, 16u);
        EXPECT_TRUE(reached.mGone);
        chain(16);
        const Platform::RemovedSome past = Platform::removeSome(folder, 100);
        EXPECT_EQ(past.mFolders, 0u);
        EXPECT_FALSE(past.mGone);
        EXPECT_TRUE(std::filesystem::exists(folder / "d/d/d/d/d/d/d/d/d/d/d/d/d/d/d/d"));
    }
}
