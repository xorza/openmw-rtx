#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// What this process does with itself that the operating systems spell differently: what it says
/// to its environment, which process it is, where it was started from, and the commands it runs. One header over
/// `processlinux.cpp` and `processwin32.cpp`, the way `file.hpp` sits over its two, and no
/// `#ifdef` anywhere the ray tracer asks these questions.
namespace Platform::Process
{
    /// The three below write the process's environment, which a read on another thread races: each is called
    /// before the process starts a thread, as a program's settings of its own libraries are.

    /// Gives `name` the value `value` in this process's environment unless the shell already gave
    /// it one: a default the program states, and never a word over the shell's. Answers whether
    /// the default took, so a program whose promise rests on it can say when the shell's word
    /// stood instead.
    bool setEnvironmentDefault(const char* name, const char* value);

    /// Gives `name` the value `value` in this process's environment, over whatever it had.
    void setEnvironment(const char* name, const char* value);

    /// Gives `name` the path `value`, over whatever it had: in the system's own spelling of a path,
    /// which on Windows is wide. A path narrowed to a `char` value there goes through the code page,
    /// and a folder named outside it is either refused or another folder.
    void setEnvironmentPath(const char* name, const std::filesystem::path& value);

    /// The path `name` holds in this process's environment, read as `setEnvironmentPath` writes
    /// one, or nothing where it holds none.
    std::optional<std::filesystem::path> environmentPath(const char* name);

    /// The file this process runs: the running file itself, not `argv[0]`, which a shell may have
    /// given as a bare name or a relative path. Nothing where the system would not say.
    std::optional<std::filesystem::path> executable();

    /// This process's command line as UTF-8, from the `argc` and `argv` its `main` was handed: on
    /// Windows from the wide line the system keeps, because `argv` is in the system's code page
    /// there.
    std::vector<std::string> commandLine(std::int32_t argc, char** argv);

    /// The parent's console taken on, where the process has none and its parent does, with its streams that were not
    /// redirected and UTF-8 for its output: Windows', where a program built for the window starts without one. Nothing
    /// on Linux, where a process's terminal is its parent's already.
    void attachParentConsole();

    /// Whether the standard error is a terminal that takes ANSI colours: a Windows console in virtual terminal mode,
    /// or, there and on Linux, a character device under a `TERM`.
    bool standardErrorTakesColour();

    /// What the system ends a program's file name with: `.exe` on Windows, nothing on Linux.
    std::string_view executableSuffix();

    /// This process's id, as the system numbers processes: what a reading that names processes
    /// tells this one from the rest by.
    std::uint32_t currentId();

    /// Whether a process with the id `id` is running now, whoever owns it. An id the system never
    /// hands out answers no, nought and one past `pid_t` among them, which POSIX reads as a group
    /// or as every process. An id is used again once its process ends, and on POSIX a process that
    /// ended is still there until its parent collects it, so a yes can be another process's or one
    /// that is over: what this settles exactly is the no.
    bool isRunning(std::uint32_t id);

    /// The system's id of the calling thread: what a crash dump and a debugger number threads by.
    /// Safe inside a signal handler.
    std::uint64_t currentThreadId();

    /// Whether the standard input is a terminal: a person at a shell started this process, and a
    /// dialog box is the wrong way to tell them something. Never on Windows, where the game shows its
    /// boxes however it was started, as upstream's fatal error does.
    bool startedFromTerminal();

    /// Whether this process's session shows a desktop, which a swapchain is presented to. **A Windows
    /// session a service starts shows none**, an SSH server's among them: its window station is not visible
    /// (`WSF_VISIBLE`), though a window opens there, and an AMD driver refuses a swapchain on it with
    /// `VK_ERROR_FORMAT_NOT_SUPPORTED`. Elsewhere true: whether a display server is there is SDL's to find as
    /// it starts its video.
    bool showsADesktop();

    /// `text` as one word of the system's shell: in single quotes for a POSIX one, where nothing
    /// inside them is expanded, a quote inside closed, escaped and opened again; in double quotes
    /// for `cmd`, which has no others. Throws `std::invalid_argument` on Windows for a text that
    /// holds two `%` or a `"`: `cmd` expands a `%NAME%` inside its quotes and ends the word at a
    /// quote. A lone `%` names nothing and stays.
    std::string shellWord(std::string_view text);

    /// How a command the shell ran ended.
    struct CommandEnd
    {
        /// What it exited with: a status on POSIX, and on Windows the whole code, which an
        /// exception's is. Nought where a signal ended it.
        std::uint32_t mExitCode = 0;

        /// The signal that ended it, on a system that has them. Nought where it exited.
        std::int32_t mSignal = 0;

        bool succeeded() const { return mExitCode == 0 && mSignal == 0; }

        std::string describe() const
        {
            return mSignal != 0 ? "signal " + std::to_string(mSignal) : "exit code " + std::to_string(mExitCode);
        }
    };

    /// Runs `line` through the system's shell and waits for it. `cmd /c` takes a line in one more
    /// pair of quotes, which this adds, so a line of `shellWord`s means the same on either.
    CommandEnd runShell(const std::string& line);

    /// Keeps every thread of this process, those running now and those started after, on the
    /// performance cores where the system has two core types, and answers how many logical CPUs that
    /// is: nought where it has one type, or does not say which is which, and the system's own choice
    /// stands. **For a measured run**: an efficiency core runs the walk at about half the speed,
    /// and which core the system picks changes from one run to the next.
    std::size_t keepToPerformanceCores();

    /// How many logical CPUs this process may run its threads on: those its affinity, or on Windows its
    /// default CPU sets, leave it, so a process `keepToPerformanceCores` kept counts those it kept, and
    /// `std::thread::hardware_concurrency`, which counts every CPU the system has, where the system
    /// says nothing narrower. At least one.
    std::size_t usableCpuCount();

    /// Starts this process again, from the top, with glibc's `malloc` on transparent huge pages —
    /// `GLIBC_TUNABLES=glibc.malloc.hugetlb=1` — where the shell named no tunables of its own: Linux alone,
    /// and before any thread starts, since what replaces the process keeps none. Returns where it does not
    /// restart: on another system, where the shell's word stands, and where the system would not start it.
    ///
    /// **For a measured run.** On 4 KiB pages the heap's physical placement, which decides the cache sets it
    /// shares, is the system's draw on every run: six runs of one build at `one-cell-walk` read walk medians
    /// of 0.40 to 0.49 ms, and on huge pages 0.41 each.
    void restartOnHugePages(char** argv);

    /// Takes the process off transparent huge pages from here on, for every mapping it makes and every child it starts
    /// (Linux's `PR_SET_THP_DISABLE`), and answers whether the system took it: what a run that asks what a kernel
    /// giving huge pages to every mapping adds to the heap's free memory sets. A system with no transparent huge pages,
    /// Windows among them, already runs without, and answers true.
    bool refuseTransparentHugePages();

    /// Who carries a process's picture to the person at it.
    enum class DesktopSession : std::uint8_t
    {
        /// The machine's own screen.
        Console,
        /// A remote display protocol, which draws to a display of its own and encodes it.
        Remote,
    };

    /// The session this process runs in, as Windows says it (`WTSClientProtocolType`, and for the console the
    /// session attached to the machine's screen). Nothing on Linux, where no call says who carries the picture, in
    /// a Windows service's session, which has no screen, or where Windows would not say.
    std::optional<DesktopSession> desktopSession();

    /// `Platform::LinuxText::hugePageShare` of this process, now. Nothing on a system that is not Linux,
    /// or where the rollup cannot be read.
    std::optional<float> hugePageShare();

    /// `Platform::LinuxText::compactionStalls` of the machine, now: what a run on huge pages reads
    /// beside its frames, since a heap the kernel compacts for one stalls the frame that asked.
    /// Nothing on a system that is not Linux, or where the counters cannot be read.
    std::optional<std::uint64_t> compactionStalls();

    /// **What a process holds of the system's memory, as the system counts it**: its anonymous memory resident and
    /// kept elsewhere, and every page it has resident, a mapped file's and shared memory's with the anonymous, now and
    /// at the most since it started, which the system keeps and a reading at a stop's end misses.
    ///
    /// **Elsewhere is not the same on every system, and says which it is**: on Linux what is swapped out (`VmSwap`); on
    /// Windows the private memory committed and not in the working set, which counts what the page file holds, what the
    /// system trimmed onto its standby list and an integrated GPU's pages alike. The Windows machine's Repack tour
    /// called 13.3 GiB of 15.9 not resident with its device held under 4 GiB, its frames as fast as with 7.2 GiB
    /// (`docs/research/2026-11-18-device-memory-as-the-system-counts-it.md`).
    struct MemoryHeld
    {
        enum class Elsewhere : std::uint8_t
        {
            SwappedOut,
            CommittedNotResident,
        };

        std::uint64_t mAnonymousResident = 0;
        std::uint64_t mAnonymousElsewhere = 0;
        Elsewhere mElsewhereIs = Elsewhere::SwappedOut;

        /// Every resident page, and the most there were at once (`VmRSS` and `VmHWM`; the working set and its peak).
        std::uint64_t mResident = 0;
        std::uint64_t mResidentMost = 0;

        bool operator==(const MemoryHeld&) const = default;

        std::uint64_t anonymousBytes() const { return mAnonymousResident + mAnonymousElsewhere; }
    };

    /// `MemoryHeld` of this process, now: what a run on a machine short of memory reads at every stop, since
    /// what it holds the system takes from everything else. Nothing where the system does not say.
    std::optional<MemoryHeld> memoryHeld();

    /// **What holds a process's committed private memory**, split by who keeps it: the regions of the heaps the
    /// process's allocators keep, and every other private region, with how many there are, the largest of them and how
    /// many are that large, which is what names a driver's or a library's own allocation by the size it takes.
    struct PrivateMemoryHeld
    {
        std::uint64_t mHeaps = 0;
        std::uint64_t mOther = 0;
        std::uint32_t mOtherRegions = 0;
        std::uint64_t mLargestOther = 0;
        std::uint32_t mLargestOtherRegions = 0;
    };

    /// `PrivateMemoryHeld` of this process, now, walked region by region and every heap block by block under the heap's
    /// lock, so asked once a run, at its end: what names the memory a Windows process holds past its heap. Nothing on
    /// Linux, where `memoryHeld` and the heap's own report (`Platform::heapHeld`) already part the two, and where
    /// the system does not say.
    std::optional<PrivateMemoryHeld> privateMemoryHeld();

    /// **What the graphics driver holds for this process**, by the regions the kernel's DRM accounting names for it
    /// (`drm-usage-stats`, amdgpu's regions): what its buffers come to in the device's own memory (`vram`) and in the
    /// system's memory the device maps (`gtt`), what of each stands there now, and what the driver moved out to the
    /// system's memory beyond the device's reach (`cpu`), where a buffer waits to be moved back before the device can
    /// read it. Read once a stop, every client of the process summed. Nothing on a system or driver that states none.
    struct DriverMemory
    {
        std::uint64_t mTotalVram = 0;
        std::uint64_t mResidentVram = 0;
        std::uint64_t mTotalGtt = 0;
        std::uint64_t mResidentGtt = 0;
        std::uint64_t mResidentCpu = 0;

        bool operator==(const DriverMemory&) const = default;
    };

    /// `DriverMemory` of this process, now.
    std::optional<DriverMemory> driverMemory();

    /// **What a process took of its machine since it started**, every thread's share, those that ended among them:
    /// how long it has lived, the processor time it ran in its own code and in the system's, and the page faults it
    /// took. Counts that only grow, so two readings' difference (`since`) is what the span between them took.
    struct Usage
    {
        /// What its read and write calls moved and in how many calls, whatever they read: a file's bytes the system
        /// held in memory count as those it fetched do, and so do a pipe's.
        struct Calls
        {
            std::uint64_t mReadCalls = 0;
            std::uint64_t mWriteCalls = 0;
            std::uint64_t mReadBytes = 0;
            std::uint64_t mWrittenBytes = 0;

            bool operator==(const Calls&) const = default;

            constexpr Calls since(const Calls& earlier) const
            {
                return Calls{ .mReadCalls = mReadCalls - earlier.mReadCalls,
                    .mWriteCalls = mWriteCalls - earlier.mWriteCalls,
                    .mReadBytes = mReadBytes - earlier.mReadBytes,
                    .mWrittenBytes = mWrittenBytes - earlier.mWrittenBytes };
            }
        };

        /// What reached the storage under the files, in bytes: what the process caused to be fetched, a page of a
        /// mapped file among them, and what it dirtied that the system then owes the storage.
        struct Storage
        {
            std::uint64_t mReadBytes = 0;
            std::uint64_t mWrittenBytes = 0;

            bool operator==(const Storage&) const = default;

            constexpr Storage since(const Storage& earlier) const
            {
                return Storage{ .mReadBytes = mReadBytes - earlier.mReadBytes,
                    .mWrittenBytes = mWrittenBytes - earlier.mWrittenBytes };
            }
        };

        /// How many times a thread gave the processor up to wait, and how many times the system took it away.
        struct Switches
        {
            std::uint64_t mVoluntary = 0;
            std::uint64_t mInvoluntary = 0;

            bool operator==(const Switches&) const = default;

            constexpr Switches since(const Switches& earlier) const
            {
                return Switches{ .mVoluntary = mVoluntary - earlier.mVoluntary,
                    .mInvoluntary = mInvoluntary - earlier.mInvoluntary };
            }
        };

        std::chrono::nanoseconds mLived{};
        std::chrono::nanoseconds mUser{};
        std::chrono::nanoseconds mSystem{};
        std::uint64_t mFaults = 0;

        /// **What a system may not say, each nothing there and apart from the rest**: the calls, on a Linux kernel
        /// built without their accounting (`CONFIG_TASK_XACCT`); and what Linux tells apart and Windows does not, the
        /// faults that waited on storage, of `mFaults`, the storage's own traffic, of the calls', and the switches.
        std::optional<Calls> mCalls{};
        std::optional<std::uint64_t> mMajorFaults{};
        std::optional<Storage> mStorage{};
        std::optional<Switches> mSwitches{};

        bool operator==(const Usage&) const = default;

        /// What the process took between `earlier` and this reading, a later one of the same process: each count's
        /// difference, and what only one of the two tells apart as nothing.
        constexpr Usage since(const Usage& earlier) const
        {
            Usage spent{
                .mLived = mLived - earlier.mLived,
                .mUser = mUser - earlier.mUser,
                .mSystem = mSystem - earlier.mSystem,
                .mFaults = mFaults - earlier.mFaults,
            };
            if (mCalls.has_value() && earlier.mCalls.has_value())
                spent.mCalls = mCalls->since(*earlier.mCalls);
            if (mMajorFaults.has_value() && earlier.mMajorFaults.has_value())
                spent.mMajorFaults = *mMajorFaults - *earlier.mMajorFaults;
            if (mStorage.has_value() && earlier.mStorage.has_value())
                spent.mStorage = mStorage->since(*earlier.mStorage);
            if (mSwitches.has_value() && earlier.mSwitches.has_value())
                spent.mSwitches = mSwitches->since(*earlier.mSwitches);
            return spent;
        }
    };

    /// `Usage` of this process, now: a handful of system calls, asked at a stop's end and never on a frame. Nothing
    /// where the system does not say its times or when it started.
    std::optional<Usage> usage();

    /// **What the machine's tasks waited for and what it swapped, since it started**: how long at least one task
    /// stood stalled for memory, and how long every task that could run did, the same for storage (Linux's pressure
    /// stall information, `some` and `full`), and the bytes the system moved out to its swap and back. **The
    /// machine's, and not this process's alone**: what a run on a machine short of memory reads beside its frames,
    /// since a frame stalled there is the machine's reclaim, compaction or swap, and no zone of the frame holds it.
    struct MachineStalls
    {
        std::chrono::microseconds mMemorySome{};
        std::chrono::microseconds mMemoryFull{};
        std::chrono::microseconds mStorageSome{};
        std::chrono::microseconds mStorageFull{};
        std::uint64_t mSwappedInBytes = 0;
        std::uint64_t mSwappedOutBytes = 0;

        bool operator==(const MachineStalls&) const = default;

        /// What the machine stalled and swapped between `earlier` and this reading, a later one.
        constexpr MachineStalls since(const MachineStalls& earlier) const
        {
            return MachineStalls{
                .mMemorySome = mMemorySome - earlier.mMemorySome,
                .mMemoryFull = mMemoryFull - earlier.mMemoryFull,
                .mStorageSome = mStorageSome - earlier.mStorageSome,
                .mStorageFull = mStorageFull - earlier.mStorageFull,
                .mSwappedInBytes = mSwappedInBytes - earlier.mSwappedInBytes,
                .mSwappedOutBytes = mSwappedOutBytes - earlier.mSwappedOutBytes,
            };
        }
    };

    /// `MachineStalls` of this machine, now. Nothing on a system that is not Linux, or on a kernel that accounts no
    /// pressure (`CONFIG_PSI`, `psi=0`).
    std::optional<MachineStalls> machineStalls();
}
