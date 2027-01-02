#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <components/platform/linuxtext.hpp>

namespace {
using Cpus = std::optional<std::vector<std::uint32_t>>;

/// **A CPU list is single CPUs and ranges, both ends in, with the line break sysfs writes**, and
/// anything else is not one: an empty list, an empty item, a range backwards, a sign, a number
/// past the kernel's 8192.
TEST(PlatformLinuxTextTest, aCpuListNamesItsSingleCpusAndBothEndsOfItsRanges) {
    EXPECT_EQ(
        Platform::LinuxText::parseCpuList("0-15\n"), (Cpus{ { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 } })
    );
    EXPECT_EQ(Platform::LinuxText::parseCpuList("0-2,8,16-17"), (Cpus{ { 0, 1, 2, 8, 16, 17 } }));
    EXPECT_EQ(Platform::LinuxText::parseCpuList("3"), (Cpus{ { 3 } }));
    EXPECT_EQ(Platform::LinuxText::parseCpuList("5-5"), (Cpus{ { 5 } }));
    EXPECT_EQ(Platform::LinuxText::parseCpuList("8191"), (Cpus{ { 8191 } }));

    for (const std::string_view text :
        { "", "\n", ",", "0,", ",0", "0-", "-3", "3-1", "a", "0-x", "+1", "8192", "0-8192", "1 2" }) {
        EXPECT_EQ(Platform::LinuxText::parseCpuList(text), std::nullopt) << '"' << text << '"';
    }
}

/// **The share of anonymous memory on huge pages, by hand from a rollup**: 6144 kB of 8192 on
/// transparent ones is 0.75; 2048 kB reserved beside 2048 anonymous, none of it transparent, is
/// half; none on huge pages is nought. Nothing where there is no anonymous memory, where a
/// field the share needs is not a number of kilobytes, or where the rollup is empty.
TEST(PlatformLinuxTextTest, theHugePageShareIsWhatTheKernelGaveOfTheAnonymousMemory) {
    const auto rollup = [](std::string_view anonymous, std::string_view transparent, std::string_view reserved) {
        return "556796d45000-7fff9e1d9000 ---p 00000000 00:00 0                          [rollup]\n"
               "Rss:                2292 kB\nAnonymous:     "
            + std::string(anonymous) + " kB\nKSM:                   0 kB\nAnonHugePages:  " + std::string(transparent)
            + " kB\nShmemPmdMapped:        0 kB\nPrivate_Hugetlb:  " + std::string(reserved) + " kB\n";
    };

    EXPECT_EQ(Platform::LinuxText::hugePageShare(rollup("8192", "6144", "0")), 0.75f);
    EXPECT_EQ(Platform::LinuxText::hugePageShare(rollup("2048", "0", "2048")), 0.5f);
    EXPECT_EQ(Platform::LinuxText::hugePageShare(rollup("8192", "0", "0")), 0.0f);
    EXPECT_EQ(Platform::LinuxText::hugePageShare(rollup("0", "0", "0")), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::hugePageShare(rollup("8192", "lots", "0")), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::hugePageShare(""), std::nullopt);
}

/// **The compaction stalls are the `compact_stall` counter's**, among the kernel's others: 42 where it
/// says 42, and nothing where it names none or its value is not a number.
TEST(PlatformLinuxTextTest, theCompactionStallsAreTheKernelsCounter) {
    EXPECT_EQ(
        Platform::LinuxText::compactionStalls("compact_migrate_scanned 9\ncompact_stall 42\ncompact_fail 1\n"),
        std::optional<std::uint64_t>(42)
    );
    EXPECT_EQ(Platform::LinuxText::compactionStalls("compact_stall 7"), std::optional<std::uint64_t>(7));
    EXPECT_EQ(Platform::LinuxText::compactionStalls("compact_fail 1\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::compactionStalls("compact_stall many\n"), std::nullopt);
}

/// **What the kernel swapped is its two counters, in pages**: 3 in and 7 out among the others, and nothing
/// where either is missing or no number.
TEST(PlatformLinuxTextTest, theSwappedPagesAreTheKernelsTwoCounters) {
    using Platform::LinuxText::SwappedPages;
    EXPECT_EQ(
        Platform::LinuxText::swappedPages("pgpgout 5\npswpin 3\npswpout 7\npgfault 9\n"),
        std::optional<SwappedPages>(SwappedPages{ .mIn = 3, .mOut = 7 })
    );
    EXPECT_EQ(Platform::LinuxText::swappedPages("pswpin 3\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::swappedPages("pswpin 3\npswpout many\n"), std::nullopt);
}

/// **A pressure file's stalls are the totals of its two lines, in microseconds**, whatever its averages say:
/// 23007920 some and 22273338 full; and nothing where a line is missing, as the processor's file once had no
/// `full`, where a line states no total, or where one is no number.
TEST(PlatformLinuxTextTest, aPressureFilesStallsAreItsTwoTotalsInMicroseconds) {
    using Platform::LinuxText::PressureStalls;
    EXPECT_EQ(
        Platform::LinuxText::pressureStalls(
            "some avg10=0.00 avg60=1.25 avg300=0.40 total=23007920\n"
            "full avg10=0.00 avg60=0.00 avg300=0.00 total=22273338\n"
        ),
        std::optional<PressureStalls>(PressureStalls{
            .mSome = std::chrono::microseconds(23007920), .mFull = std::chrono::microseconds(22273338) })
    );
    EXPECT_EQ(Platform::LinuxText::pressureStalls("some avg10=0.00 avg60=0.00 avg300=0.00 total=5\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::pressureStalls("some avg10=0.00\nfull avg10=0.00 total=1\n"), std::nullopt);
    EXPECT_EQ(
        Platform::LinuxText::pressureStalls("some avg10=0.00 total=many\nfull avg10=0.00 total=1\n"), std::nullopt
    );
}

/// An older kernel writes the CPU's file without a `full` line.
TEST(PlatformLinuxTextTest, aPressureFilesSomeLineIsReadAlone) {
    EXPECT_EQ(
        Platform::LinuxText::pressureSome("some avg10=0.00 avg60=0.00 avg300=0.00 total=5\n"),
        std::chrono::microseconds(5)
    );
    EXPECT_EQ(Platform::LinuxText::pressureSome("full avg10=0.00 total=5\n"), std::nullopt);
}

/// **On its battery is a machine that has one and nothing else online**, and a mouse's battery is none of the
/// machine's.
TEST(PlatformLinuxTextTest, aMachineIsOnItsBatteryWhereNothingElseFeedsIt) {
    using Platform::LinuxText::onBattery;
    using Platform::LinuxText::PowerSupply;
    const PowerSupply battery{ .mType = "Battery\n", .mScope = {}, .mOnline = {} };
    const PowerSupply mouse{ .mType = "Battery\n", .mScope = "Device\n", .mOnline = "1\n" };
    const auto adapter
        = [](const char* const online) { return PowerSupply{ .mType = "Mains\n", .mScope = {}, .mOnline = online }; };
    EXPECT_EQ(onBattery(std::array{ battery, adapter("1\n"), mouse }), std::optional(false));
    EXPECT_EQ(onBattery(std::array{ battery, adapter("2\n") }), std::optional(false));
    EXPECT_EQ(onBattery(std::array{ battery, adapter("0\n"), mouse }), std::optional(true));
    EXPECT_EQ(onBattery(std::array{ battery }), std::optional(true));
    EXPECT_EQ(onBattery(std::array{ adapter("1\n"), mouse }), std::nullopt);
}

TEST(PlatformLinuxTextTest, aProfileUnderTheBalancedOneHoldsTheMachineBack) {
    for (const char* const profile : { "low-power\n", "cool\n", "quiet\n" }) {
        EXPECT_TRUE(Platform::LinuxText::isHeldBack(profile)) << profile;
    }
    for (const char* const profile : { "balanced\n", "balanced-performance\n", "performance\n", "custom\n", "" }) {
        EXPECT_FALSE(Platform::LinuxText::isHeldBack(profile)) << profile;
    }
}

/// **A process's I/O counts are its calls' four fields and the storage's two, each apart**: 100 and 200 bytes in
/// 3 and 4 calls, and 4096 and 8192 bytes of storage, where the bytes of writes cancelled, 12288, are not the bytes
/// written; a kernel that writes no `write_bytes` states the calls and no storage, one whose `rchar` is no number
/// the storage and no calls.
TEST(PlatformLinuxTextTest, aProcesssIoCountsAreItsCallsAndItsStorageEachApart) {
    using Platform::LinuxText::IoCounts;
    using Platform::Process::Usage;
    constexpr Usage::Calls calls{ .mReadCalls = 3, .mWriteCalls = 4, .mReadBytes = 100, .mWrittenBytes = 200 };
    constexpr Usage::Storage storage{ .mReadBytes = 4096, .mWrittenBytes = 8192 };
    EXPECT_EQ(
        Platform::LinuxText::ioCounts(
            "rchar: 100\nwchar: 200\nsyscr: 3\nsyscw: 4\nread_bytes: 4096\n"
            "write_bytes: 8192\ncancelled_write_bytes: 12288\n"
        ),
        (IoCounts{ .mCalls = calls, .mStorage = storage })
    );
    EXPECT_EQ(
        Platform::LinuxText::ioCounts(
            "rchar: 100\nwchar: 200\nsyscr: 3\nsyscw: 4\nread_bytes: 4096\n"
            "cancelled_write_bytes: 12288\n"
        ),
        (IoCounts{ .mCalls = calls, .mStorage = std::nullopt })
    );
    EXPECT_EQ(
        Platform::LinuxText::ioCounts(
            "rchar: many\nwchar: 200\nsyscr: 3\nsyscw: 4\nread_bytes: 4096\n"
            "write_bytes: 8192\n"
        ),
        (IoCounts{ .mCalls = std::nullopt, .mStorage = storage })
    );
}

/// **The available memory is `MemAvailable`, in bytes**: 2 kB is 2048 bytes among the other fields,
/// and nothing where the field is missing, its value no number, or its unit not kilobytes.
TEST(PlatformLinuxTextTest, theAvailableMemoryIsMemAvailableInBytes) {
    EXPECT_EQ(
        Platform::LinuxText::availableMemory(
            "MemTotal:       65000000 kB\nMemFree:          100 kB\n"
            "MemAvailable:          2 kB\nBuffers:            1 kB\n"
        ),
        std::optional<std::uint64_t>(2048)
    );
    EXPECT_EQ(Platform::LinuxText::availableMemory("MemTotal:       65000000 kB\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::availableMemory("MemAvailable: many kB\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::availableMemory("MemAvailable: 2 MB\n"), std::nullopt);
}

/// **A DRM client is its `drm-client-id` and its `drm-total-` and `drm-resident-` sizes, in bytes**, as amdgpu
/// writes them: client 224; a size in KiB is 1024 bytes a unit, one in MiB 1048576, one with no unit bytes; a
/// region the file names not is nought; a file with no `drm-driver` is no client, nor one with no id to tell it
/// from its duplicates, and a size or an id that is no number, or a size in a unit it does not name, is nothing.
TEST(PlatformLinuxTextTest, aDrmClientIsItsIdAndItsTotalAndResidentSizesInBytes) {
    constexpr std::string_view handheld
        = "pos:\t0\nflags:\t02100002\ndrm-driver:\tamdgpu\ndrm-client-id:\t224\n"
          "drm-total-cpu:\t0\ndrm-resident-cpu:\t3 KiB\n"
          "drm-total-gtt:\t12304 KiB\ndrm-resident-gtt:\t26584 KiB\n"
          "drm-total-vram:\t2 MiB\ndrm-resident-vram:\t14372 KiB\n"
          "drm-memory-vram:\t14372 KiB\ndrm-memory-gtt: \t26584 KiB\n";
    EXPECT_EQ(
        Platform::LinuxText::driverClient(handheld),
        (Platform::LinuxText::DriverClient{ .mId = 224,
            .mMemory = Platform::Process::DriverMemory{ .mTotalVram = 2 * 1048576,
                .mResidentVram = 14372 * 1024,
                .mTotalGtt = 12304 * 1024,
                .mResidentGtt = 26584 * 1024,
                .mResidentCpu = 3 * 1024 } })
    );
    EXPECT_EQ(
        Platform::LinuxText::driverClient("drm-driver:\tamdgpu\ndrm-client-id:\t7\ndrm-total-gtt:\t5\n"),
        (Platform::LinuxText::DriverClient{ .mId = 7, .mMemory = Platform::Process::DriverMemory{ .mTotalGtt = 5 } })
    );
    EXPECT_EQ(Platform::LinuxText::driverClient("pos:\t0\nflags:\t02\n"), std::nullopt) << "a socket's";
    EXPECT_EQ(Platform::LinuxText::driverClient("drm-driver:\tamdgpu\ndrm-total-gtt:\t5\n"), std::nullopt) << "no id";
    EXPECT_EQ(Platform::LinuxText::driverClient("drm-driver:\tamdgpu\ndrm-client-id:\tx\n"), std::nullopt);
    EXPECT_EQ(
        Platform::LinuxText::driverClient("drm-driver:\tamdgpu\ndrm-client-id:\t1\ndrm-total-gtt:\tmany\n"),
        std::nullopt
    );
    EXPECT_EQ(
        Platform::LinuxText::driverClient("drm-driver:\tamdgpu\ndrm-client-id:\t1\ndrm-total-gtt:\t5 GiB\n"),
        std::nullopt
    );
}

/// **What the system leaves a process is `MemAvailable` less its `VmSwap`**: 8 kB available with 3 kB of the
/// process in swap is 5 kB, 5120 bytes; with more in swap than is available, none; with no swap line, all 8;
/// with no `MemAvailable`, nothing. The kernel counts what it freed by swapping the process out as available,
/// which the process takes back.
TEST(PlatformLinuxTextTest, whatTheSystemLeavesAProcessIsItsRoomLessItsSwap) {
    EXPECT_EQ(
        Platform::LinuxText::availableMemory("MemTotal:       65000000 kB\nMemAvailable:          8 kB\n"),
        std::optional<std::uint64_t>(8192)
    );
    EXPECT_EQ(Platform::LinuxText::availableMemory("MemTotal: 1 kB\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::lessSwap(8192, "RssAnon:\t2 kB\nVmSwap:\t       3 kB\n"), 5120u);
    EXPECT_EQ(Platform::LinuxText::lessSwap(8192, "VmSwap:\t9 kB\n"), 0u);
    EXPECT_EQ(Platform::LinuxText::lessSwap(8192, "RssAnon:\t2 kB\n"), 8192u);
    EXPECT_EQ(Platform::LinuxText::lessSwap(8192, ""), 8192u) << "a status that would not read";
}

/// **The memory held is `RssAnon`, `VmSwap`, `VmRSS` and `VmHWM`, in bytes**, from a status's tab-separated
/// lines: 2 kB of anonymous memory resident is 2048 bytes and 3 kB swapped 3072, of 9000 kB resident now and
/// 9500 at the most; nothing where one is missing or not in kilobytes.
TEST(PlatformLinuxTextTest, theMemoryHeldIsFourFieldsOfTheStatusInBytes) {
    using Platform::Process::MemoryHeld;
    EXPECT_EQ(
        Platform::LinuxText::memoryHeld(
            "Name:\topenmw\nVmHWM:\t    9500 kB\nVmRSS:\t     9000 kB\n"
            "RssAnon:\t       2 kB\nRssFile:\t     100 kB\nVmSwap:\t       3 "
            "kB\n"
        ),
        (MemoryHeld{ .mAnonymousResident = 2048,
            .mAnonymousElsewhere = 3072,
            .mElsewhereIs = MemoryHeld::Elsewhere::SwappedOut,
            .mResident = 9000 * 1024,
            .mResidentMost = 9500 * 1024 })
    );
    EXPECT_EQ(Platform::LinuxText::memoryHeld("VmHWM:\t2 kB\nVmRSS:\t2 kB\nRssAnon:\t2 kB\n"), std::nullopt)
        << "no swap line";
    EXPECT_EQ(Platform::LinuxText::memoryHeld("VmRSS:\t2 kB\nRssAnon:\t2 kB\nVmSwap:\t3 kB\n"), std::nullopt)
        << "no line of the most";
    EXPECT_EQ(
        Platform::LinuxText::memoryHeld("VmHWM:\t2 kB\nVmRSS:\t2 kB\nRssAnon:\t2 MB\nVmSwap:\t3 kB\n"), std::nullopt
    );
}

/// **The file cache is the files' pages on both lists, in bytes**: 5 kB active and 7 inactive are 12288 bytes,
/// the anonymous lists left out; nothing where either is missing.
TEST(PlatformLinuxTextTest, theFileCacheIsTheFilesPagesOnBothLists) {
    EXPECT_EQ(
        Platform::LinuxText::fileCache(
            "Active(anon):     900 kB\nInactive(anon):   800 kB\n"
            "Active(file):       5 kB\nInactive(file):     7 kB\n"
        ),
        std::optional<std::uint64_t>(12288)
    );
    EXPECT_EQ(Platform::LinuxText::fileCache("Active(file):       5 kB\n"), std::nullopt);
}

/// **The cgroup is the v2 line's path, and its bytes a number or no limit**: `/user.slice/app` from a
/// list with a v1 line before it, the root as `/`, and nothing where no `0::` line names a path; a
/// limit of 1073741824 with its line break, nothing for `max`, an empty file or a word.
TEST(PlatformLinuxTextTest, theCgroupIsTheUnifiedLinesPathAndItsBytesANumber) {
    EXPECT_EQ(
        Platform::LinuxText::unifiedCgroup("1:name=systemd:/x\n0::/user.slice/app\n"),
        std::optional<std::string_view>("/user.slice/app")
    );
    EXPECT_EQ(Platform::LinuxText::unifiedCgroup("0::/\n"), std::optional<std::string_view>("/"));
    EXPECT_EQ(Platform::LinuxText::unifiedCgroup("1:name=systemd:/x\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::unifiedCgroup("0::\n"), std::nullopt);

    // **A walk up from a group ends at the root, and visits it**: a cgroup namespace shows a container its own
    // group as the root, whose limit is the one it has.
    EXPECT_EQ(Platform::LinuxText::cgroupParent("/user.slice/app"), std::optional<std::string_view>("/user.slice"));
    EXPECT_EQ(Platform::LinuxText::cgroupParent("/user.slice"), std::optional<std::string_view>("/"));
    EXPECT_EQ(Platform::LinuxText::cgroupParent("/"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::cgroupParent(""), std::nullopt);

    EXPECT_EQ(Platform::LinuxText::cgroupBytes("1073741824\n"), std::optional<std::uint64_t>(1073741824));
    EXPECT_EQ(Platform::LinuxText::cgroupBytes("max\n"), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::cgroupBytes(""), std::nullopt);
    EXPECT_EQ(Platform::LinuxText::cgroupBytes("12 bytes\n"), std::nullopt);
}

/// **A cgroup's room is its limit less what it holds that is not pages of files**: of 1000 bytes under a limit of
/// 1500, 300 inactive and 200 active pages of files leave 500 held and 1000 of room, where the limit less the
/// whole was 500; `anon` and `file`, which holds both, are not read twice, nor is `inactive_file_extra`. Nothing
/// held past the limit is room; file pages past what the group holds leave the whole limit.
TEST(PlatformLinuxTextTest, aCgroupsRoomIsItsLimitLessWhatItHoldsThatIsNotFilePages) {
    constexpr std::string_view stat
        = "anon 400\nfile 600\ninactive_anon 1\nactive_anon 2\n"
          "inactive_file 300\nactive_file 200\ninactive_file_extra 7\n";
    EXPECT_EQ(Platform::LinuxText::cgroupFileBytes(stat), 500u);
    EXPECT_EQ(Platform::LinuxText::cgroupFileBytes("inactive_file 300\n"), 300u);
    EXPECT_EQ(Platform::LinuxText::cgroupFileBytes("active_file 200"), 200u);
    EXPECT_EQ(Platform::LinuxText::cgroupFileBytes("active_file many\ninactive_file 5 kB\n"), 0u);
    EXPECT_EQ(Platform::LinuxText::cgroupFileBytes(""), 0u);

    EXPECT_EQ(Platform::LinuxText::cgroupRoom(1500, 1000, 500), 1000u);
    EXPECT_EQ(Platform::LinuxText::cgroupRoom(1500, 1000, 0), 500u);
    EXPECT_EQ(Platform::LinuxText::cgroupRoom(1500, 2000, 100), 0u);
    EXPECT_EQ(Platform::LinuxText::cgroupRoom(1500, 1000, 4000), 1500u);
}

/// **A process's stat is read past the last parenthesis**, so a name that holds one, a space and a state's letter
/// is still a name: the state, the fourth field (`ppid`), the twentieth field (`num_threads`) and the twenty-second
/// (`starttime`), as `proc_pid_stat(5)` numbers them from one. Anything else is not one: no name, a text that stops
/// before the start time, a state of two letters, a count that is not a number.
TEST(PlatformLinuxTextTest, aProcessStatIsItsStateThreadsAndStartPastItsName) {
    constexpr std::string_view running
        = "4242 (a) S 9) R 1 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 7 0 123456 1000 50 0 0\n";
    EXPECT_EQ(
        Platform::LinuxText::processStat(running),
        (Platform::LinuxText::ProcessStat{ .mState = 'R', .mParent = 1, .mThreads = 7, .mStartTicks = 123456 })
    );
    EXPECT_EQ(
        Platform::LinuxText::processStat("7 (zombie) Z 42 7 7 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 99"),
        (Platform::LinuxText::ProcessStat{ .mState = 'Z', .mParent = 42, .mThreads = 1, .mStartTicks = 99 })
    );

    for (const std::string_view text : { "", "4242 a R 1 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 7 0 123456",
             "4242 (a) R 1 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 7 0",
             "4242 (a) R x 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 7 0 123456",
             "4242 (a) RS 1 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 7 0 123456",
             "4242 (a) R 1 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 x 0 123456",
             "4242 (a) R 1 4242 4242 0 -1 4194560 100 0 0 0 5 3 0 0 20 0 7 0 -1" }) {
        EXPECT_EQ(Platform::LinuxText::processStat(text), std::nullopt) << '"' << text << '"';
    }
}

/// **A tracer is named by the status's own line**, nought where none traces: not by a line that only holds the
/// name, one with no number, or one past what an id holds (2^32 = 4294967296).
TEST(PlatformLinuxTextTest, aTracerIsWhatTheStatusNames) {
    EXPECT_EQ(Platform::LinuxText::tracerPid("Name:\ta\nPPid:\t1\nTracerPid:\t0\nUid:\t5\n"), 0u);
    EXPECT_EQ(Platform::LinuxText::tracerPid("Name:\ta\nPPid:\t1\nTracerPid:\t4242\nUid:\t5\n"), 4242u);
    EXPECT_EQ(Platform::LinuxText::tracerPid("TracerPid:\t4294967295"), 4294967295u);

    for (const std::string_view text : { "", "PPid:\t1\n", "Name:\tTracerPid:\t7\n", "TracerPid:\t\n",
             "TracerPid:\tx\n", "TracerPid:\t4294967296\n" }) {
        EXPECT_EQ(Platform::LinuxText::tracerPid(text), std::nullopt) << '"' << text << '"';
    }
}

/// **A PCI id is `0x` and four hexadecimal digits, with the line break sysfs writes**: NVIDIA's
/// `0x10de` is 4318, upper case as well, and anything else is not one: no prefix, three or five
/// digits, a sign, a word, an empty file.
TEST(PlatformLinuxTextTest, aPciIdIsFourHexadecimalDigitsAfterItsPrefix) {
    EXPECT_EQ(Platform::LinuxText::pciId("0x10de\n"), std::optional<std::uint16_t>(0x10DE));
    EXPECT_EQ(Platform::LinuxText::pciId("0x10DE"), std::optional<std::uint16_t>(4318));
    EXPECT_EQ(Platform::LinuxText::pciId("0x1002\n"), std::optional<std::uint16_t>(0x1002));
    EXPECT_EQ(Platform::LinuxText::pciId("0xffff\n"), std::optional<std::uint16_t>(65535));

    for (const std::string_view text :
        { "", "\n", "10de\n", "0x10d\n", "0x10de0\n", "0x+10d", "0xgggg", "0x10de\n\n", "0X10de" }) {
        EXPECT_EQ(Platform::LinuxText::pciId(text), std::nullopt) << '"' << text << '"';
    }
}
} // namespace
