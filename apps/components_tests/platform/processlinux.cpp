#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <unistd.h>

#include <components/files/conversion.hpp>
#include <components/platform/linuxtext.hpp>
#include <components/platform/memory.hpp>
#include <components/platform/process.hpp>
#include <components/testing/util.hpp>

namespace {
/// **The running file, and not a name a shell was given**: this binary itself, which stands on
/// the disk where the system says.
TEST(RtxPlatformProcessTest, theExecutableIsTheRunningFile) {
    const std::optional<std::filesystem::path> self = Platform::Process::executable();
    ASSERT_TRUE(self.has_value());
    EXPECT_EQ(self->filename(), "components-tests");
    EXPECT_TRUE(self->is_absolute());
    EXPECT_TRUE(std::filesystem::is_regular_file(*self));
}

/// **A word is one word to the shell, whatever is in it**: a space, a quote — closed, escaped and
/// opened again — and a dollar sign nothing expands. Spelt as the shell reads it, and read by
/// the shell: `[` compares the word with the text written another way, so what is checked is
/// what the shell makes of it and not only its spelling.
TEST(RtxPlatformProcessTest, aShellWordIsOneWordWhateverIsInIt) {
    const std::string word = Platform::Process::shellWord("it's here $HOME");
    EXPECT_EQ(word, "'it'\\''s here $HOME'");
    EXPECT_TRUE(Platform::Process::runShell("[ " + word + " = \"it's here \\$HOME\" ]").succeeded());
}

/// **Linux shows a desktop wherever it is asked**: whether a display server is there is SDL's to find, so a
/// presenting run goes on to the swapchain and says what failed there.
TEST(RtxPlatformProcessTest, aDesktopIsShownWhateverTheSession) {
    EXPECT_TRUE(Platform::Process::showsADesktop());
}

/// **How a command ended, as the shell ran it**: an exit code, and apart from it the signal that
/// ended a command which did not exit. 9 is `SIGKILL` on every POSIX system.
TEST(RtxPlatformProcessTest, aCommandEndsWithItsExitCodeOrItsSignal) {
    const Platform::Process::CommandEnd exited = Platform::Process::runShell("exit 3");
    EXPECT_EQ(exited.mExitCode, 3u);
    EXPECT_EQ(exited.mSignal, 0);
    EXPECT_FALSE(exited.succeeded());
    EXPECT_EQ(exited.describe(), "exit code 3");

    const Platform::Process::CommandEnd killed = Platform::Process::runShell("kill -KILL $$");
    EXPECT_EQ(killed.mExitCode, 0u);
    EXPECT_EQ(killed.mSignal, 9);
    EXPECT_FALSE(killed.succeeded());
    EXPECT_EQ(killed.describe(), "signal 9");

    EXPECT_TRUE(Platform::Process::runShell("true").succeeded());
}

/// **A process runs until it ends, and an id no process has is no process**: this one, then a
/// shell that wrote its own id and exited, then nought and the id past `pid_t`, which `kill`
/// would read as this process group and as every process there is.
TEST(RtxPlatformProcessTest, aProcessIsRunningUntilItEnds) {
    EXPECT_TRUE(Platform::Process::isRunning(Platform::Process::currentId()));

    const std::filesystem::path written = TestingOpenMW::outputFilePath("ended-shell-id");
    ASSERT_TRUE(
        Platform::Process::runShell("echo $$ > " + Platform::Process::shellWord(Files::pathToUnicodeString(written)))
            .succeeded()
    );
    std::uint32_t ended = 0;
    std::ifstream(written) >> ended;
    ASSERT_NE(ended, 0u) << "the shell wrote no id";
    EXPECT_FALSE(Platform::Process::isRunning(ended));

    EXPECT_FALSE(Platform::Process::isRunning(0));
    EXPECT_FALSE(Platform::Process::isRunning(0xFFFFFFFFu));
}

/// **A process kept to some CPUs has that many to use**, one at least and never more than it had, and a call that asks
/// for more than are left changes nothing: the second counts those the first left. In a child, so this binary keeps the
/// system's choice of cores.
TEST(RtxPlatformProcessTest, aProcessKeepsToAsManyCpusAsItIsTold) {
    EXPECT_EXIT(
        {
            const std::size_t all = Platform::Process::usableCpuCount();
            const std::size_t two = std::min<std::size_t>(2, all);
            const auto keeps = [](const std::size_t asked, const std::size_t kept) {
                return Platform::Process::keepToCpus(asked) == kept && Platform::Process::usableCpuCount() == kept;
            };
            std::_Exit(keeps(all + 1, all) && keeps(two, two) && keeps(all, two) && keeps(1, 1) ? 0 : 1);
        },
        ::testing::ExitedWithCode(0), ""
    );
}

/// **Every thread keeps to the performance cores where sysfs lists them apart**, one started
/// before the call and one after it alike, and nothing is done where it does not list them. Read
/// back as the kernel states each thread's mask, in its `status`; where there is no such file
/// to read, the answer alone is checked. The CPUs the process may then run on are
/// those it kept, and where it kept none, no more than the system has. In a child, so this binary
/// keeps the system's choice of cores.
TEST(RtxPlatformProcessTest, everyThreadKeepsToThePerformanceCoresWhereTheSystemListsThem) {
    std::ifstream listed("/sys/devices/cpu_core/cpus");
    const std::optional<std::vector<std::uint32_t>> performance = Platform::LinuxText::parseCpuList(
        std::string{ std::istreambuf_iterator<char>(listed), std::istreambuf_iterator<char>() }
    );

    EXPECT_EXIT(
        {
            std::atomic<bool> done{ false };
            const auto wait = [&] {
                while (!done.load()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            };
            std::thread before(wait);
            const std::size_t kept = Platform::Process::keepToPerformanceCores();
            std::thread after(wait);

            std::int32_t failure = 0;
            if (kept != (performance.has_value() ? performance->size() : 0)) {
                failure = 1;
            }

            std::size_t threads = 0;
            std::error_code error;
            for (const auto& task : std::filesystem::directory_iterator("/proc/self/task", error)) {
                std::ifstream status(task.path() / "status");
                for (std::string line; std::getline(status, line);) {
                    constexpr std::string_view key = "Cpus_allowed_list:";
                    if (!line.starts_with(key)) {
                        continue;
                    }
                    ++threads;
                    if (performance.has_value()
                        && Platform::LinuxText::parseCpuList(std::string_view(line).substr(key.size() + 1))
                            != performance) {
                        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): stdio, in a child
                        static_cast<void>(std::fprintf(stderr, "%s\n", line.c_str()));
                        failure = 2;
                    }
                }
            }
            if (!error && threads < 3) {
                failure = 3;
            }

            const std::size_t usable = Platform::Process::usableCpuCount();
            if (kept > 0 && usable != kept) {
                failure = 4;
            }
            if (usable < 1 || usable > std::max<std::size_t>(1, std::thread::hardware_concurrency())) {
                failure = 5;
            }

            done = true;
            before.join();
            after.join();
            std::_Exit(failure);
        },
        ::testing::ExitedWithCode(0), ""
    );
}

/// **The memory the process may still take is stated on Linux, and no more than the machine has**:
/// more than nought and at most its physical pages; unstated, and not a read that failed, on a system with no
/// `/proc/meminfo`.
TEST(RtxPlatformProcessTest, theAvailableMemoryIsWhatTheMachineHasAtMost) {
    const Result<std::uint64_t, Platform::MemoryUnread> available = Platform::availableMemory();
    if (!std::filesystem::exists("/proc/meminfo")) {
        ASSERT_FALSE(available.isOk());
        EXPECT_EQ(available.error(), Platform::MemoryUnread::Unstated);
        return;
    }
    ASSERT_TRUE(available.isOk());
    EXPECT_GT(available.value(), 0u);
    EXPECT_LE(
        available.value(),
        static_cast<std::uint64_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE))
    );
}

/// **Linux tells apart what Windows does not**: the faults that waited on storage, no more than the faults in
/// all, the storage's own traffic and the switches, of which a process that has started and read its own
/// accounting has given the processor up at least once.
TEST(RtxPlatformProcessTest, whatTheProcessTookTellsStorageAndSwitchesApart) {
    const std::optional<Platform::Process::Usage> usage = Platform::Process::usage();
    ASSERT_TRUE(usage.has_value());
    ASSERT_TRUE(usage->mMajorFaults.has_value());
    EXPECT_LE(*usage->mMajorFaults, usage->mFaults);
    EXPECT_TRUE(usage->mStorage.has_value());
    ASSERT_TRUE(usage->mSwitches.has_value());
    EXPECT_GT(usage->mSwitches->mVoluntary + usage->mSwitches->mInvoluntary, 0u);
}

/// **The machine's stalls are stated where the kernel accounts pressure, and never run back**: a kernel
/// with no `/proc/pressure` states none.
TEST(RtxPlatformProcessTest, theMachinesStallsAreStatedWhereTheKernelAccountsPressure) {
    const std::optional<Platform::Process::MachineStalls> before = Platform::Process::machineStalls();
    ASSERT_EQ(before.has_value(), std::filesystem::exists("/proc/pressure/memory"));
    if (!before.has_value()) {
        return;
    }
    EXPECT_LE(before->mMemoryFull, before->mMemorySome) << "every task stalled is some task stalled";
    EXPECT_LE(before->mStorageFull, before->mStorageSome);
    const std::optional<Platform::Process::MachineStalls> after = Platform::Process::machineStalls();
    ASSERT_TRUE(after.has_value());
    EXPECT_GE(after->mMemorySome, before->mMemorySome);
    EXPECT_GE(after->mStorageSome, before->mStorageSome);
    EXPECT_GE(after->mSwappedInBytes, before->mSwappedInBytes);
    EXPECT_GE(after->mSwappedOutBytes, before->mSwappedOutBytes);
}
} // namespace
