#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/crashcatcher/notes/crashnote.hpp>

namespace Crash {
/// The minidump stream the monitor writes the summary into, so the dump carries the text the
/// log got: "OMW" and a version.
inline constexpr std::uint32_t sSummaryStream = 0x4F4D5701;

/// The exception code Crashpad gives a dump the process asked for rather than one a fault raised
/// (`DumpWithoutCrash`'s, spelled "simulated"), which the monitor reads as no fault and the notes
/// then name; Windows alone writes a code for it.
inline constexpr std::uint32_t sSimulatedException = 0x517a7ed;

/// What a report is: a crash, which Crashpad's handler took, or a hang, which the monitor's watch
/// found and took a dump of itself.
enum class ReportKind : std::uint8_t {
    Crash,
    Hang,
};

/// What the monitor learnt of one report, in words and numbers it can print on any system.
struct CrashFacts {
    ReportKind mKind = ReportKind::Crash;

    NotesRead mNotes;

    /// The exception, as the system names it and with what it says of the fault: "SIGSEGV at
    /// 0x10", "EXCEPTION_ACCESS_VIOLATION reading 0x10". Empty for a hang, and for a crash the
    /// game asked for, which faulted nothing.
    std::string mException;

    /// How long the game drew no frame, for a hang.
    std::uint32_t mStalledFor = 0;

    /// How long the game had run when the dump was taken, where the snapshot says.
    std::optional<std::chrono::seconds> mUptime;

    /// Frames the game had drawn, as the page counted them: what lines a report up with the log.
    std::uint64_t mFrames = 0;

    /// The instruction it stopped at, as a module and an offset in it.
    std::string mWhere;

    /// Values on its stack that point into a module's code, nearest first, in the same form.
    /// Candidates and not frames: an exact stack comes from the dump and the release's symbols.
    std::vector<std::string> mStack;

    /// What the game said of itself: the version, the renderer, the device.
    std::vector<std::pair<std::string, std::string>> mAnnotations;

    /// What each thread of a game that hangs stands in, a line each (`describeStands`).
    std::vector<std::string> mStands;

    /// What the game's vitals board says of its last minute, a line each (`describeVitals`).
    std::vector<std::string> mVitals;

    /// The dump's file, which the package holds. Empty where none was written.
    std::string mDump;
};

/// Why `std::terminate` ran, as a report names it: the uncaught exception's message where there
/// is one, written into `into` and cut to what a note holds. Called from inside a terminate
/// handler, where the exception is still current, so it allocates nothing: an uncaught
/// `std::bad_alloc` is one of the reasons it names.
std::string_view terminateReason(std::span<char, sNoteCapacity> into);

/// Who reads a summary: the player, in the log and the report the package holds, or anybody,
/// in the public issue the player is offered to open.
struct SummaryReaders {
    /// Whether anybody does. **What the public reads names no folder of the user's**, which
    /// names the account and often the player: the dump by its file alone, since the package
    /// carries it, and `mHome` as `~` wherever a line spells it — an exception's message
    /// carries whatever path it was handed.
    bool mPublic = false;

    /// The user's home folder in UTF-8 (`Platform::userHome`), or empty where the system names
    /// none.
    std::string mHome;
};

/// What the report is, as the summary's first line says it without the thread: an issue's title.
std::string title(const CrashFacts& facts, const SummaryReaders& readers);

/// The summary of `facts`, a line each into `lines`, each without the log's time stamp or a
/// line end, what the vitals say last, as an issue too long is cut at its end. The same lines on every system,
/// whichever of them wrote the report.
void summarise(const CrashFacts& facts, std::vector<std::string>& lines, const SummaryReaders& readers);

/// Writes every spelling of `home` in `text` as `~`. Nothing for an empty `home`.
void nameHome(std::string& text, std::string_view home);

/// `value` in hexadecimal, as the facts write an address or a code: `0x10`.
std::string hex(std::uint64_t value);

/// The names a system gives its codes, as an exception's facts spell them.
using CodeNames = std::span<const std::pair<std::uint32_t, std::string_view>>;

/// `code`'s name in `names`, or `otherwise` where it has none.
std::string nameOf(CodeNames names, std::uint32_t code, std::string otherwise);
} // namespace Crash
