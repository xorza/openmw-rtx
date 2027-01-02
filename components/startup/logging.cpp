#include "logging.hpp"

#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>

#include <SDL3/SDL_messagebox.h>

#include <components/common/language/result.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/common/text/conversion.hpp>
#include <components/common/text/lower.hpp>
#include <components/common/vitals/label.hpp>
#include <components/crashcatcher/crash.hpp>
#include <components/crashcatcher/crashanswering.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/debug/debuglog.hpp>
#include <components/debug/logbuffer.hpp>
#include <components/files/fixedpath.hpp>
#include <components/platform/appendfile.hpp>
#include <components/platform/localtime.hpp>
#include <components/platform/process.hpp>
#include <components/threads/guarded.hpp>
#include <components/version/version.hpp>

namespace Startup {
namespace {
LogListener logListener;
LogCounter* logCounter = nullptr;
} // namespace

void setLogListener(LogListener listener) {
    // Under the lock a logging thread reads and calls the listener under: a listener replaced while other
    // threads log was read half assigned.
    const std::unique_lock lock = Debug::lockLog();
    logListener = std::move(listener);
}

LogCounting::LogCounting(Vitals::Board& board)
    : mCounter(board) {
    const std::unique_lock lock = Debug::lockLog();
    assert(logCounter == nullptr && "the log counted into two boards");
    logCounter = &mCounter;
}

LogCounting::~LogCounting() {
    const std::unique_lock lock = Debug::lockLog();
    logCounter = nullptr;
}

namespace {
/// The catcher `wrapApplication` started, none where it did not: with the folder `OPENMW_CRASH_REPORTS`
/// named, which stands over the one the configuration names (`setupLogging`).
struct Catcher {
    std::optional<std::filesystem::path> mNamedReports;
};

std::optional<Catcher> sCatcher;

/// The folder under the user data folder that the reports go to, both before the configuration
/// names that folder and after.
constexpr std::string_view sReportFolder = "crashes";

class DebugOutputBase : public Debug::LogBuffer {
protected:
    void write(Debug::Level level, std::string_view msg) override {
        char prefix[32];
        std::size_t prefixSize = 0;
        {
            prefix[0] = '[';
            const auto now = std::chrono::system_clock::now();
            const auto time = std::chrono::system_clock::to_time_t(now);
            const std::tm timeInfo = Platform::localTime(time).value_or(std::tm{});
            prefixSize = std::strftime(prefix + 1, sizeof(prefix) - 1, "%T", &timeInfo) + 1;
            char levelLetter = " EWIVD*"[static_cast<std::int32_t>(level)];
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): written in place
            prefixSize += static_cast<std::size_t>(snprintf(
                prefix + prefixSize, sizeof(prefix) - prefixSize, ".%03u %c] ", static_cast<std::uint32_t>(ms % 1000),
                levelLetter
            ));
        }

        while (!msg.empty()) {
            if (msg[0] == 0) {
                break;
            }
            std::size_t lineSize = 1;
            while (lineSize < msg.size() && msg[lineSize - 1] != '\n') {
                lineSize++;
            }
            // **One write a line, its stamp with it**: the crash catcher's monitor appends its
            // summaries to the log from a process of its own, and one that came between a
            // stamp and its text split the line in two. One line held for all writers, whom
            // `Log`'s lock takes one at a time, as the stream's own buffer needs it to.
            mLine.assign(prefix, prefixSize);
            // The view is handed on with its size beside it.
            // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
            mLine.append(msg.data(), lineSize);
            writeImpl(mLine.data(), static_cast<std::streamsize>(mLine.size()), level);
            if (logCounter != nullptr) {
                // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
                logCounter->count(level, std::string_view(msg.data(), lineSize));
            }
            if (logListener) {
                logListener(
                    // The view is handed on with its size beside it.
                    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
                    level, std::string_view(prefix, prefixSize), std::string_view(msg.data(), lineSize)
                );
            }
            msg = msg.substr(lineSize);
        }
    }

    virtual std::streamsize writeImpl(const char* str, std::streamsize size, Debug::Level debugLevel) { return size; }

private:
    std::string mLine;
};

struct Record {
    std::string mValue;
    Debug::Level mLevel;
};

std::deque<Record> globalBuffer;

Color getColor(Debug::Level level) {
    switch (level) {
        case Debug::Error:
            return Red;
        case Debug::Warning:
            return Yellow;
        case Debug::Info:
            return Reset;
        case Debug::Verbose:
        case Debug::Debug:
            return DarkGray;
        case Debug::All:
            return Reset;
    }
    return Reset;
}

bool useColoredOutput() {
    return std::getenv("NO_COLOR") == nullptr && Platform::Process::standardErrorTakesColour();
}

/// The log's own file, written as it was said, at its end whoever else wrote there since: the
/// crash catcher's monitor appends its summaries from a process of its own
/// (`Platform::AppendFile`).
class Identity {
public:
    explicit Identity(const Platform::AppendFile& file)
        : mFile(file) {}

    void write(const char* str, std::streamsize size, Debug::Level /*level*/) {
        mFile.write(std::string_view(str, static_cast<std::size_t>(size)));
    }

private:
    const Platform::AppendFile& mFile;
};

class Coloured {
public:
    explicit Coloured(std::ostream& stream)
        : mStream(stream)
        // TODO: check which stream is stderr?
        , mUseColor(useColoredOutput()) {}

    void write(const char* str, std::streamsize size, Debug::Level level) {
        if (mUseColor) {
            mStream << "\033[0;" << getColor(level) << 'm';
        }
        mStream.write(str, size);
        if (mUseColor) {
            mStream << "\033[0;" << Reset << 'm';
        }
        mStream.flush();
    }

private:
    std::ostream& mStream;
    bool mUseColor;
};

class Buffer {
public:
    explicit Buffer(std::size_t capacity, std::deque<Record>& buffer)
        : mCapacity(capacity)
        , mBuffer(buffer) {}

    void write(const char* str, std::streamsize size, Debug::Level debugLevel) {
        while (mBuffer.size() >= mCapacity) {
            mBuffer.pop_front();
        }
        mBuffer.push_back(Record{ .mValue = std::string(str, static_cast<std::size_t>(size)), .mLevel = debugLevel });
    }

private:
    std::size_t mCapacity;
    std::deque<Record>& mBuffer;
};

template <class First, class Second>
class Tee : public DebugOutputBase {
public:
    explicit Tee(First first, Second second)
        : mFirst(first)
        , mSecond(second) {}

    std::streamsize writeImpl(const char* str, std::streamsize size, Debug::Level debugLevel) override {
        mFirst.write(str, size, debugLevel);
        mSecond.write(str, size, debugLevel);
        return size;
    }

private:
    First mFirst;
    Second mSecond;
};

Debug::Level toLevel(std::string_view value) {
    if (value == "ERROR") {
        return Debug::Error;
    }
    if (value == "WARNING") {
        return Debug::Warning;
    }
    if (value == "INFO") {
        return Debug::Info;
    }
    if (value == "VERBOSE") {
        return Debug::Verbose;
    }
    if (value == "DEBUG") {
        return Debug::Debug;
    }

    return Debug::Verbose;
}

std::unique_ptr<std::ostream> rawStdout = nullptr;
std::unique_ptr<std::ostream> rawStderr = nullptr;
std::unique_ptr<Mutex> rawStderrMutex = nullptr;
Platform::AppendFile logfile;

std::optional<Tee<Identity, Coloured>> standardOut;
std::optional<Tee<Identity, Coloured>> standardErr;
std::optional<Tee<Buffer, Coloured>> bufferedOut;
std::optional<Tee<Buffer, Coloured>> bufferedErr;

/// Has `std::cout` and `std::cerr` write into `out` and `err`. What was written and not flushed goes where it was
/// written: a stream does not flush the buffer it leaves.
void redirectStreams(std::streambuf* out, std::streambuf* err) {
    std::cout.flush();
    std::cerr.flush();
    std::cout.rdbuf(out);
    std::cerr.rdbuf(err);
}
} // namespace

std::ostream& getRawStdout() {
    return rawStdout ? *rawStdout : std::cout;
}

std::ostream& getRawStderr() {
    return rawStderr ? *rawStderr : std::cerr;
}

Threads::Locked<std::ostream&> getLockedRawStderr() {
    return Threads::Locked<std::ostream&>(*rawStderrMutex, getRawStderr());
}

Debug::Level getDebugLevel() {
    if (const char* env = getenv("OPENMW_DEBUG_LEVEL")) {
        return toLevel(env);
    }

    return Debug::Verbose;
}

void setupLogging(
    const std::filesystem::path& logDir,
    const std::filesystem::path& userData,
    std::string_view appName
) {
    Log::sMinDebugLevel = getDebugLevel();
    Log::sWriteLevel = true;

    const std::filesystem::path logFile = logDir / (Common::lowerCase(appName) + ".log");
    // Emptied once and then opened to append, so every write lands at the end of the file: the
    // crash catcher's monitor appends its summaries from a process of its own, and a write at
    // this process's own offset would land over them.
    logfile = Platform::AppendFile::open(logFile, Platform::AppendStart::Emptied);

    Identity log(logfile);

    standardOut.emplace(log, Coloured(*rawStdout));
    standardErr.emplace(log, Coloured(*rawStderr));
    // Before the lines held until now are replayed, as what the streams still hold is the last of them.
    redirectStreams(&*standardOut, &*standardErr);

    for (const Record& v : globalBuffer) {
        log.write(v.mValue.data(), static_cast<std::streamsize>(v.mValue.size()), v.mLevel);
    }

    globalBuffer.clear();

    // The catcher started before the log and the user data folder were known, in `wrapApplication`; its
    // summaries land in this log from now on, and its packages in the configured folder.
    if (!sCatcher.has_value()) {
        return;
    }
    Crash::setLogFile(logFile);
    const std::filesystem::path reports = sCatcher->mNamedReports.value_or(userData / sReportFolder);
    if (!sCatcher->mNamedReports.has_value()) {
        Crash::setReportFolder(reports);
    }
    Log(Debug::Info) << "Crash reports go to " << reports;
}

std::int32_t wrapApplication(
    std::int32_t (*innerApplication)(std::int32_t argc, char* argv[]),
    std::int32_t argc,
    char* argv[],
    std::string_view appName
) {
    // Before anything else, because a monitor is this executable doing nothing but that.
    if (const std::optional<std::int32_t> monitored = Crash::runMonitorIfAsked(argc, argv)) {
        return *monitored;
    }

    // The image is kept for a monitor, so only where one will start.
    const char* const disable = std::getenv("OPENMW_DISABLE_CRASH_CATCHER");
    const bool catches = disable == nullptr || Common::toNumeric<std::int32_t>(disable, 0) == 0;
    const std::string_view unkept = catches ? Crash::keepImageMounted() : std::string_view();

    // **One rule for both boxes, the crash dialog and the fatal error**: none for whoever started
    // the game from a shell, and none where a harness asks, which a box waiting for a click would
    // stop.
    bool asks = !Platform::Process::startedFromTerminal();
    if (const char* const dialog = std::getenv("OPENMW_CRASH_DIALOG")) {
        asks = Common::toNumeric<std::int32_t>(dialog, 1) != 0;
    }

    Platform::Process::attachParentConsole();
    rawStdout = std::make_unique<std::ostream>(std::cout.rdbuf());
    rawStderr = std::make_unique<std::ostream>(std::cerr.rdbuf());
    rawStderrMutex = std::make_unique<Mutex>(Common::Label("raw stderr"));

    constexpr std::size_t bufferCapacity = 1024;

    bufferedOut.emplace(Buffer(bufferCapacity, globalBuffer), Coloured(*rawStdout));
    bufferedErr.emplace(Buffer(bufferCapacity, globalBuffer), Coloured(*rawStderr));

    redirectStreams(&*bufferedOut, &*bufferedErr);

    // **Before the application, so a crash while the configuration is read is caught too.** The
    // reports go under the user data folder, which is known before any configuration is, and the
    // log is handed over once `setupLogging` knows it. What this says lands in the log then,
    // since the lines before it are held until it opens.
    if (catches) {
        Crash::Settings settings;
        settings.mApplication = std::string(appName);
        settings.mIssues = "https://github.com/xorza/openmw-rtx/issues";
        const std::optional<std::filesystem::path> reports = Platform::Process::environmentPath("OPENMW_CRASH_REPORTS");
        settings.mReportFolder = reports.value_or(Files::FixedPath<>("openmw").getUserDataPath() / sReportFolder);
        settings.mAnswering = asks ? Crash::Answering(Crash::AskThePlayer{}) : Crash::Answering(Crash::AskNobody{});
        // A harness's End in place of the player's where it names one, spelled as the monitor
        // reads it (`Crash::EndAfter::spell`).
        if (const char* const spelled = std::getenv("OPENMW_CRASH_END")) {
            if (const std::optional<Crash::EndAfter> after = Crash::EndAfter::read(spelled)) {
                settings.mAnswering = *after;
            } else {
                Log(Debug::Warning) << "OPENMW_CRASH_END names no End: \"" << spelled << '"';
            }
        }
        // Every application's reports carry the build they came from, the launcher's and the
        // editor's as well as the game's.
        Crash::annotate("version", Version::getOpenmwVersionDescription());
        if (std::getenv("APPIMAGE") != nullptr) {
            Crash::annotate("appimage", unkept.empty() ? "kept by its keeper" : unkept);
        }
        if (const Result<Crash::Installed, std::string_view> installed = Crash::install(settings); !installed.isOk()) {
            Log(Debug::Warning) << "No crash catcher: " << installed.error();
        } else {
            sCatcher = Catcher{ .mNamedReports = reports };
            Log(Debug::Info) << "The crash catcher's monitor is process " << installed.value().mMonitor
                             << ", which reads the game under " << installed.value().mReading
                             << (std::getenv("APPIMAGE") != nullptr && unkept.empty()
                                        ? ", and the AppImage's keeper holds its mount"
                                        : "");
            for (const std::string_view without : installed.value().mWithout) {
                Log(Debug::Warning) << "The crash catcher goes without " << without;
            }
        }
    }
    if (!unkept.empty()) {
        Log(Debug::Warning) << "The AppImage's mount is not kept for the monitor: " << unkept;
    }

    // **No frame is due once the application is over**, so the hang watch ends there, as it
    // begins at the first frame: what follows — the fatal error box, the statics' destructors,
    // a sanitizer's leak check — draws nothing, and under the address sanitizer the end of a
    // crash test outlasted its two-second limit and was reported as a second hang.
    const auto framesEnd = [] { Crash::setHangLimit(std::chrono::seconds(0)); };

    std::int32_t ret = 0;
    try {
        ret = innerApplication(argc, argv);
        framesEnd();
    } catch (const std::exception& e) {
        framesEnd();
        // Logged before the box, which holds the process until a click.
        Log(Debug::Error) << "Fatal error: " << e.what();
        if (asks) {
            SDL_ShowSimpleMessageBox(0, (std::string(appName) + ": Fatal error").c_str(), e.what(), nullptr);
        }

        ret = 1;
    }

    // Restore cout and cerr
    redirectStreams(rawStdout->rdbuf(), rawStderr->rdbuf());

    Log::sMinDebugLevel = Debug::All;
    Log::sWriteLevel = false;

    Crash::reachedEnd(ret);
    return ret;
}
} // namespace Startup
