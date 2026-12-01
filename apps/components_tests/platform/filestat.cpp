#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string_view>
#include <system_error>

#include <gtest/gtest.h>

#include <components/misc/result.hpp>
#include <components/platform/filestat.hpp>
#include <components/testing/util.hpp>

namespace Platform
{
    namespace
    {
        void write(const std::filesystem::path& path, const std::string_view text)
        {
            std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
        }

        /// **A file's stat is its size and both its times, and a file replaced with its size and its time written
        /// kept is told by the other**: three bytes written, then three others with the time written put back as an
        /// extraction restores it. The size and that time stand as they were, and the time the record changed has
        /// moved. A file of another length is told by its size, and no file answers the system's error.
        TEST(PlatformFileStatTest, aFileReplacedWithItsSizeAndItsTimeWrittenKeptIsToldByItsChange)
        {
            const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "stat.bin";
            write(path, "one");
            const Result<FileStat, std::error_code> first = statOf(path);
            ASSERT_TRUE(first.isOk());
            EXPECT_EQ(first.value().mSize, 3u);
            EXPECT_EQ(first.value().mModified, std::filesystem::last_write_time(path));
            EXPECT_EQ(statOf(path).value(), first.value()) << "a file that stood as it was";

            // A system that stamps a change by a coarse clock gives two changes inside one of its steps one reading:
            // the replacement is made again until its step has passed, a few milliseconds of writes at the most.
            constexpr std::size_t writesMost = 1'000'000;
            FileStat second;
            std::size_t writes = 0;
            do
            {
                write(path, "two");
                std::filesystem::last_write_time(path, first.value().mModified);
                second = statOf(path).value();
                ++writes;
            } while (second.mChanged == first.value().mChanged && writes < writesMost);
            EXPECT_EQ(second.mSize, 3u);
            EXPECT_EQ(second.mModified, first.value().mModified);
            EXPECT_NE(second.mChanged, first.value().mChanged);

            write(path, "three");
            EXPECT_EQ(statOf(path).value().mSize, 5u);
            EXPECT_FALSE(statOf(TestingOpenMW::currentTestDirPath() / "none.bin").isOk());
        }
    }
}
