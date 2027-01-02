#include "crashpadsummarysource.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <minidump/minidump_user_extension_stream_data_source.h>
#include <snapshot/annotation_snapshot.h>
#include <snapshot/cpu_context.h>
#include <snapshot/exception_snapshot.h>
#include <snapshot/memory_snapshot.h>
#include <snapshot/module_snapshot.h>
#include <snapshot/process_snapshot.h>
#include <snapshot/thread_snapshot.h>
#include <util/misc/uuid.h>

#include <components/common/language/cstringview.hpp>
#include <components/common/vitals/threadstand.hpp>
#include <components/crashcatcher/notes/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/userhome.hpp>

#include "crashmonitorlog.hpp"
#include "crashpadmonitorsystem.hpp"
#include "crashstands.hpp"
#include "crashvitals.hpp"

namespace Crash {
namespace {
/// The module an address lies in, and the offset in it: "openmw.exe+0x112a9a7".
std::string locate(const std::vector<const crashpad::ModuleSnapshot*>& modules, std::uint64_t address) {
    for (const crashpad::ModuleSnapshot* module : modules) {
        if (address >= module->Address() && address - module->Address() < module->Size()) {
            const std::string path = module->Name();
            const std::size_t slash = path.find_last_of("/\\");
            return (slash == std::string::npos ? path : path.substr(slash + 1)) + "+"
                + hex(address - module->Address());
        }
    }

    return {};
}

class Collect final : public crashpad::MemorySnapshot::Delegate {
public:
    explicit Collect(std::vector<std::uint8_t>& into)
        : mInto(into) {}

    bool MemorySnapshotDelegateRead(void* data, std::size_t size) override {
        const auto* const bytes = static_cast<const std::uint8_t*>(data);
        mInto.assign(bytes, bytes + size);
        return true;
    }

private:
    std::vector<std::uint8_t>& mInto;
};

/// Values on the faulting thread's stack, from its stack pointer up, that point into a
/// module: the return addresses among them, and some that only look like one.
void scanStack(
    const crashpad::ProcessSnapshot& snapshot,
    std::uint64_t thread,
    const crashpad::CPUContext& context,
    std::vector<std::string>& into
) {
    constexpr std::size_t sCandidates = 16;

    for (const crashpad::ThreadSnapshot* one : snapshot.Threads()) {
        const crashpad::MemorySnapshot* const stack = one->ThreadID() == thread ? one->Stack() : nullptr;
        if (stack == nullptr) {
            continue;
        }

        std::vector<std::uint8_t> bytes;
        Collect collect(bytes);
        if (!stack->Read(&collect)) {
            return;
        }

        const std::size_t word = context.Is64Bit() ? 8 : 4;
        const std::uint64_t sp = context.StackPointer();
        std::size_t at = sp >= stack->Address() && sp - stack->Address() < bytes.size()
            ? static_cast<std::size_t>(sp - stack->Address())
            : 0;
        at -= at % word;

        const std::vector<const crashpad::ModuleSnapshot*> modules = snapshot.Modules();
        for (; at + word <= bytes.size() && into.size() < sCandidates; at += word) {
            std::uint64_t value = 0;
            std::copy_n(bytes.data() + at, word, reinterpret_cast<std::uint8_t*>(&value));
            // A value spilled twice in a row is one address, and names one frame at most.
            if (std::string where = locate(modules, value); !where.empty() && (into.empty() || into.back() != where)) {
                into.push_back(std::move(where));
            }
        }
        return;
    }
}

/// The registers `thread` stood at as the snapshot was taken, or null where it holds no such
/// thread.
const crashpad::CPUContext* contextOf(const crashpad::ProcessSnapshot& snapshot, std::uint64_t thread) {
    for (const crashpad::ThreadSnapshot* one : snapshot.Threads()) {
        if (one->ThreadID() == thread) {
            return one->Context();
        }
    }
    return nullptr;
}

/// A table that travels as the annotation `name` of the module that holds it, which is this executable, or empty.
/// Copied, as a module answers its annotations by value.
std::vector<std::uint8_t> tableOf(const crashpad::ProcessSnapshot& process, const CStringView name) {
    for (const crashpad::ModuleSnapshot* module : process.Modules()) {
        for (crashpad::AnnotationSnapshot& annotation : module->AnnotationObjects()) {
            if (annotation.name == name) {
                return std::move(annotation.value);
            }
        }
    }
    return {};
}

class TextStream final : public crashpad::MinidumpUserExtensionStreamDataSource {
public:
    TextStream(const std::uint32_t type, std::string text)
        : MinidumpUserExtensionStreamDataSource(type)
        , mText(std::move(text)) {}

    std::size_t StreamDataSize() override { return mText.size(); }

    bool ReadStreamData(Delegate* delegate) override {
        return delegate->ExtensionStreamDataSourceRead(mText.data(), mText.size());
    }

private:
    std::string mText;
};
} // namespace

std::unique_ptr<crashpad::MinidumpUserExtensionStreamDataSource> makeTextStream(
    const std::uint32_t type,
    std::string text
) {
    return std::make_unique<TextStream>(type, std::move(text));
}

std::unique_ptr<crashpad::MinidumpUserExtensionStreamDataSource> HistorySource::ProduceStreamData(
    crashpad::ProcessSnapshot*
) {
    try {
        std::string history = describeVitalsHistory(mPage);
        return history.empty() ? nullptr : makeTextStream(sHistoryStream, std::move(history));
    } catch (const std::exception&) {
        return nullptr;
    }
}

void SessionReports::add(const crashpad::UUID& id, const ReportKind kind) {
    const std::scoped_lock lock(mMutex);
    mSession.mIds.push_back(id);
    mSession.mCrashed = mSession.mCrashed || kind == ReportKind::Crash;
}

void SessionReports::setLast(LastReport last) {
    const std::scoped_lock lock(mMutex);
    mSession.mLast = std::move(last);
}

SessionReports::Taken SessionReports::take() {
    const std::scoped_lock lock(mMutex);
    return std::move(mSession);
}

std::unique_ptr<crashpad::MinidumpUserExtensionStreamDataSource> SummarySource::ProduceStreamData(
    crashpad::ProcessSnapshot* snapshot
) {
    crashpad::UUID report{};
    snapshot->ReportID(&report);
    std::unique_ptr<crashpad::MinidumpUserExtensionStreamDataSource> summary = produce(*snapshot, ReportKind::Crash, 0);
    mParts.mReports.add(report, ReportKind::Crash);
    return summary;
}

std::unique_ptr<crashpad::MinidumpUserExtensionStreamDataSource> SummarySource::produceHang(
    const crashpad::ProcessSnapshot& snapshot,
    const std::uint32_t stalledFor
) {
    return produce(snapshot, ReportKind::Hang, stalledFor);
}

std::unique_ptr<crashpad::MinidumpUserExtensionStreamDataSource> SummarySource::produce(
    const crashpad::ProcessSnapshot& snapshot,
    const ReportKind kind,
    const std::uint32_t stalledFor
) {
    crashpad::UUID report{};
    snapshot.ReportID(&report);

    // **The dump is written whatever the summary comes to**: this runs inside Crashpad's
    // handler, which a throw ends with the dump unwritten and the game left waiting on
    // it, and the monitor that reports a crash must not become one. What went wrong
    // stands where the summary would have.
    CrashFacts facts;
    facts.mKind = kind;
    facts.mStalledFor = stalledFor;
    std::string text;
    std::string failure;
    try {
        text = describe(snapshot, report.ToString() + ".dmp", facts);
    } catch (const std::exception& thrown) {
        failure = thrown.what();
    } catch (...) {
        failure = "an exception that is no std::exception";
    }

    // A report summarised in part is not left to an issue filled in with the report
    // before it, and the public reads that it failed and not why, since an error's
    // message names whatever path it was handed.
    constexpr std::string_view unsummarised = "Crash: the monitor could not summarise this report";
    if (!failure.empty()) {
        text = std::string(unsummarised) + ": " + failure;
        mParts.mLog.write(Debug::Error, { text });
        text += '\n';
        mParts.mReports.setLast(
            LastReport{ .mTitle = std::string(unsummarised), .mSummary = { std::string(unsummarised) } }
        );
    }
    return makeTextStream(sSummaryStream, std::move(text));
}

std::string SummarySource::describe(
    const crashpad::ProcessSnapshot& process,
    const std::string& dump,
    CrashFacts& facts
) {
    const crashpad::ExceptionSnapshot* const exception = process.Exception();
    if (exception != nullptr) {
        facts.mException = Monitor::describeException(*exception, mParts.mArguments.mClient);
    }

    // **A crash is about the thread that raised it, and a hang about the one that draws**, which
    // the page names: a hang's snapshot has no exception.
    Heartbeat* const page = mParts.mPage.get();
    const std::uint64_t thread = facts.mKind == ReportKind::Hang
        ? (page != nullptr ? std::atomic_ref(page->mDrawing).load() : 0)
        : (exception != nullptr ? exception->ThreadID() : 0);
    if (page != nullptr) {
        facts.mFrames = std::atomic_ref(page->mFrames).load();
    }

    const std::vector<std::uint8_t> notes = tableOf(process, sNotesAnnotation);
    readNotes(std::as_bytes(std::span(notes)), thread, facts.mNotes);
    if (facts.mKind == ReportKind::Hang) {
        const std::vector<std::uint8_t> stands = tableOf(process, Common::sStandsAnnotation);
        facts.mStands = describeStands(std::as_bytes(std::span(stands)), thread, std::chrono::steady_clock::now());
    }

    timeval started{};
    timeval taken{};
    process.ProcessStartTime(&started);
    process.SnapshotTime(&taken);
    if (started.tv_sec != 0 && taken.tv_sec >= started.tv_sec) {
        facts.mUptime = std::chrono::seconds(taken.tv_sec - started.tv_sec);
    }

    const crashpad::CPUContext* const context
        = exception != nullptr && thread == exception->ThreadID() ? exception->Context() : contextOf(process, thread);
    if (context != nullptr) {
        facts.mWhere = locate(process.Modules(), context->InstructionPointer());
        scanStack(process, thread, *context, facts.mStack);
    }

    for (const auto& [key, value] : process.AnnotationsSimpleMap()) {
        facts.mAnnotations.emplace_back(key, value);
    }
    for (const crashpad::ModuleSnapshot* module : process.Modules()) {
        for (const auto& [key, value] : module->AnnotationsSimpleMap()) {
            facts.mAnnotations.emplace_back(key, value);
        }
    }

    facts.mVitals = describeVitals(mParts.mPage);
    facts.mDump = dump;

    std::vector<std::string> lines;
    summarise(facts, lines, SummaryReaders{});
    mParts.mLog.write(Debug::Error, lines);

    const std::optional<std::filesystem::path> home = Platform::userHome();
    const SummaryReaders anybody{
        .mPublic = true,
        .mHome = home.has_value() ? Files::pathToUnicodeString(*home) : std::string(),
    };
    std::vector<std::string> shared;
    summarise(facts, shared, anybody);

    mParts.mReports.setLast(LastReport{ .mTitle = title(facts, anybody), .mSummary = std::move(shared) });

    std::string text;
    for (const std::string& line : lines) {
        text += line + '\n';
    }
    return text;
}
} // namespace Crash
