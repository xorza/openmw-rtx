#include <cstdint>
#include <filesystem>

#include <gtest/gtest.h>

#include <components/testing/util.hpp>

// An exception here ends the process, which is what this function means.
// NOLINTNEXTLINE(bugprone-exception-escape)
int main(std::int32_t argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    testing::UnitTest::GetInstance()->listeners().Append(new TestingOpenMW::FreshTestDirs);
    const std::int32_t result = RUN_ALL_TESTS();
    if (result == 0) {
        std::filesystem::remove_all(TestingOpenMW::outputDir());
    }
    return result;
}
