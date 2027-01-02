#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include <components/common/language/result.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>

#include "sweep.hpp"

namespace FailingDisk {
namespace {
using Platform::Durability;
using Platform::IoError;
using Platform::IoFailure;

std::optional<std::string> readAll(const std::filesystem::path& path) {
    Disk::FileSystem disk;
    std::string text;
    return disk.readWhole(path, text, Platform::sUnbounded).isOk() ? std::optional(text) : std::nullopt;
}

void writeAll(const std::filesystem::path& path, const std::string& text) {
    Disk::FileSystem disk;
    ASSERT_TRUE(disk.writeWhole(path, text, Durability::Whole).isOk());
}

std::size_t entriesIn(const std::filesystem::path& folder) {
    return static_cast<std::size_t>(std::distance(std::filesystem::directory_iterator(folder), {}));
}

struct WholeFileTest : testing::TestWithParam<Durability> {};

/// **A write that fails at any of its calls leaves the old file whole and nothing beside it, and says that it failed.**
/// One whose folder alone could not be synced says so (`NotDurable`), and the new file stands.
TEST_P(WholeFileTest, aFailedWriteLeavesTheOldFile) {
    std::optional<Result<void, IoError>> written;
    const std::uint64_t calls = sweep(
        Work{ .mBefore = [](const std::filesystem::path& folder) { writeAll(folder / "kept", "old"); },
            .mDo =
                [&](const std::filesystem::path& folder) {
                    Disk::FileSystem disk;
                    written = disk.writeWhole(folder / "kept", std::string(8192, 'n'), GetParam());
                },
            .mAfter =
                [&](const std::filesystem::path& folder, const bool failed, const std::string&) {
                    EXPECT_EQ(written->isOk(), !failed);
                    const bool stands = written->isOk() || written->error().mFailure == IoFailure::NotDurable;
                    EXPECT_EQ(readAll(folder / "kept"), stands ? std::string(8192, 'n') : "old");
                    EXPECT_EQ(entriesIn(folder), 1u);
                } }
    );
    // Opened, written, closed and renamed; and synced, as its folder is, once that is opened.
    EXPECT_EQ(calls, GetParam() == Durability::Synced ? 7u : 4u);
}

INSTANTIATE_TEST_SUITE_P(EachDurability, WholeFileTest, testing::Values(Durability::Whole, Durability::Synced));

/// **A read that fails at any of its calls answers that it did**, and never a part of the file as the whole of it.
TEST(FailingDiskReadTest, aFailedReadIsNoShortFile) {
    std::string text;
    bool isRead = false;
    const std::uint64_t calls = sweep(
        Work{ .mBefore = [](const std::filesystem::path& folder) { writeAll(folder / "kept", std::string(8192, 'o')); },
            .mDo =
                [&](const std::filesystem::path& folder) {
                    Disk::FileSystem disk;
                    isRead = disk.readWhole(folder / "kept", text, Platform::sUnbounded).isOk();
                },
            .mAfter =
                [&](const std::filesystem::path&, const bool failed, const std::string&) {
                    EXPECT_EQ(isRead, !failed);
                    if (isRead) {
                        EXPECT_EQ(text, std::string(8192, 'o'));
                    }
                } }
    );
    EXPECT_EQ(calls, 3u) << "opened, read, and read to the end";
}
} // namespace
} // namespace FailingDisk
