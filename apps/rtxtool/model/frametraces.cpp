#include "frametraces.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <apps/rtxtool/instruments/jsontext.hpp>
#include <apps/rtxtool/instruments/reportfile.hpp>
#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/deedlog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/rtx/renderer/framespend.hpp>

namespace RtxTool {
namespace {
using Clock = std::chrono::steady_clock;

/// The frames' own track, before the threads'. No system gives a thread this id.
constexpr std::uint64_t sFramesTrack = 0;

double microsecondsOf(const std::chrono::nanoseconds span) {
    return Common::millisecondsOf(span) * 1000.0;
}

/// Opens one event, which `}` ends: its phase, its name, its track and when it began.
void begin(
    std::string& into,
    const char phase,
    const std::string_view name,
    const std::uint64_t track,
    const Clock::time_point at
) {
    if (into.back() != '[') {
        into += ",\n";
    }
    std::format_to(
        std::back_inserter(into), R"({{"ph":"{}","name":{},"pid":1,"tid":{},"ts":{:.3f})", phase, jsonString(name),
        track, microsecondsOf(at.time_since_epoch())
    );
}

/// What a track is called, the frames' first and a kind's threads beside each other.
void nameTrack(std::string& into, const std::uint64_t track, const std::string_view name, const std::size_t order) {
    begin(into, 'M', "thread_name", track, {});
    std::format_to(std::back_inserter(into), R"(,"args":{{"name":{}}}}})", jsonString(name));
    begin(into, 'M', "thread_sort_index", track, {});
    std::format_to(std::back_inserter(into), R"(,"args":{{"sort_index":{}}}}})", order);
}

/// What is known of `deed` past its name and its time.
void describeArguments(std::string& into, const Common::Deed& deed, const Disk::FileSystem& game) {
    const auto out = std::back_inserter(into);
    std::format_to(out, R"(,"cat":"{}","args":{{"what":"{}")", nameOf(deed.mDoing), nameOf(deed.mDoing));
    if (deed.mBytes > 0) {
        std::format_to(out, R"(,"bytes":{})", deed.mBytes);
    }
    // Only a call says which file, by its row.
    if (deed.mDoing == Common::Doing::Call && deed.mSubject.has_value()) {
        const std::filesystem::path name = game.pathOf(static_cast<std::size_t>(*deed.mSubject)).filename();
        std::format_to(out, R"(,"file":{},"row":{})", jsonString(Files::pathToUnicodeString(name)), *deed.mSubject);
        if (deed.mAt.has_value()) {
            std::format_to(out, R"(,"at":{})", *deed.mAt);
        }
    }
    if (deed.mBy.has_value()) {
        std::format_to(out, R"(,"by":{})", jsonString(deed.mBy->getText()));
    }
    if (deed.mByInCalls > std::chrono::nanoseconds::zero()) {
        std::format_to(out, R"(,"by at a file, ms":{:.3f})", Common::millisecondsOf(deed.mByInCalls));
    }
    into += '}';
}

/// Whether `deed` is told of by another: a part of the `Lock` noted with it.
bool isPart(const Common::Deed& deed) {
    return deed.mDoing == Common::Doing::BehindIdle || deed.mDoing == Common::Doing::BehindCall;
}
} // namespace

Clock::time_point TracedFrame::getBegan() const {
    return mEnded
        - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double, std::milli>(getFrameMs()));
}

void FrameTraces::frame(const std::string_view stop, const Rtx::FrameSpend& spend, const Clock::time_point ended) {
    if (mFrames.empty()) {
        mStop = stop;
    }
    const TracedFrame frame{ .mNumber = mFrames.size() + 1, .mEnded = ended, .mSpend = spend };
    mFrames.push_back(frame);
    mLongest.offer(frame);
}

FrameTrace FrameTraces::take(const Clock::time_point from, const Clock::time_point to) const {
    FrameTrace trace;
    mLog.read(from, to, trace.mDeeds);
    trace.mIsCut = mLog.countLost() > 0 && (trace.mDeeds.empty() || trace.mDeeds.front().mDeed.mBegan > from);
    return trace;
}

void FrameTraces::endStop() {
    if (mFrames.empty()) {
        return;
    }
    if (!mStart.has_value()) {
        FrameTrace start = take(Clock::time_point::min(), mFrames.front().getBegan());
        start.mIsCut = mLog.countLost() > 0;
        start.mStop = "the start";
        mStart = std::move(start);
    }
    for (const TracedFrame& longest : mLongest.get()) {
        if (!mKept.keeps(longest.getFrameMs())) {
            break;
        }
        const Clock::time_point from = longest.getBegan() - sBefore;
        FrameTrace trace = take(from, longest.mEnded);
        trace.mStop = mStop;
        trace.mFrame = longest;
        std::ranges::copy_if(mFrames, std::back_inserter(trace.mFrames), [&](const TracedFrame& frame) {
            return frame.mEnded > from && frame.mEnded <= longest.mEnded;
        });
        mKept.offer(std::move(trace));
    }
    mFrames.clear();
    mLongest = {};
}

std::string FrameTraces::describe(const FrameTrace& trace, const Disk::FileSystem& game) {
    std::string text = "{\"displayTimeUnit\":\"ms\",\"otherData\":{\"stop\":" + jsonString(trace.mStop);
    if (trace.mFrame.mNumber > 0) {
        std::format_to(
            std::back_inserter(text), R"(,"frame":{},"ms":{:.3f})", trace.mFrame.mNumber, trace.mFrame.getFrameMs()
        );
    }
    std::format_to(std::back_inserter(text), R"(,"cut":{}}},"traceEvents":[)", trace.mIsCut);

    std::vector<std::pair<std::string_view, std::uint64_t>> tracks;
    tracks.reserve(trace.mDeeds.size());
    for (const Common::LoggedDeed& logged : trace.mDeeds) {
        tracks.emplace_back(logged.mRole.getText(), logged.mThread);
    }
    std::ranges::sort(tracks);
    const auto again = std::ranges::unique(tracks);
    tracks.erase(again.begin(), again.end());
    if (!trace.mFrames.empty()) {
        nameTrack(text, sFramesTrack, "frames", 0);
    }
    for (std::size_t at = 0; at < tracks.size(); ++at) {
        nameTrack(text, tracks[at].second, tracks[at].first, at + 1);
    }

    for (const TracedFrame& frame : trace.mFrames) {
        begin(text, 'X', std::format("frame {}", frame.mNumber), sFramesTrack, frame.getBegan());
        std::format_to(std::back_inserter(text), R"(,"dur":{:.3f},"args":{{)", frame.getFrameMs() * 1000.0);
        for (const Rtx::Timing stretch : Rtx::sStretches) {
            std::format_to(
                std::back_inserter(text), R"({}"{}":{:.3f})", text.back() == '{' ? "" : ",",
                Rtx::sTimings.name(stretch), frame.mSpend.at(stretch)
            );
        }
        text += "}}";
    }

    const Common::LoggedDeed* before = nullptr;
    for (std::size_t at = 0; at < trace.mDeeds.size(); ++at) {
        const Common::LoggedDeed& logged = trace.mDeeds[at];
        const Common::Deed& deed = logged.mDeed;
        // A batch is noted once for each hand it had, one after another.
        const bool isAgain = deed.mDoing == Common::Doing::Batch && before != nullptr
            && before->mDeed.mDoing == Common::Doing::Batch && before->mThread == logged.mThread
            && before->mDeed.mBegan == deed.mBegan;
        before = &logged;
        if (isAgain || isPart(deed)) {
            continue;
        }
        const std::string_view name = deed.mLabel.getText();
        if (deed.mDoing == Common::Doing::Full) {
            begin(text, 'i', name, logged.mThread, deed.mBegan);
            describeArguments(text, deed, game);
            text += R"(,"s":"t"})";
        } else if (deed.mDoing == Common::Doing::Queued) {
            // It lay there while its thread did other things, so it is no slice of the thread's.
            begin(text, 'b', name, logged.mThread, deed.mBegan);
            describeArguments(text, deed, game);
            std::format_to(std::back_inserter(text), R"(,"id":{}}})", at);
            begin(text, 'e', name, logged.mThread, deed.mBegan + deed.mTook);
            std::format_to(std::back_inserter(text), R"(,"cat":"{}","id":{}}})", nameOf(deed.mDoing), at);
        } else {
            begin(text, 'X', name, logged.mThread, deed.mBegan);
            describeArguments(text, deed, game);
            std::format_to(std::back_inserter(text), R"(,"dur":{:.3f}}})", microsecondsOf(deed.mTook));
        }
    }
    text += "]}\n";
    return text;
}

Result<void, std::string> FrameTraces::write(
    Disk::FileSystem& disk,
    const std::filesystem::path& folder,
    const Disk::FileSystem& game
) const {
    if (mStart.has_value()) {
        if (Result<void, std::string> written = writeReport(disk, folder / "start.json", describe(*mStart, game));
            !written.isOk()) {
            return written;
        }
    }
    const auto kept = mKept.get();
    for (std::size_t at = 0; at < kept.size(); ++at) {
        if (Result<void, std::string> written
            = writeReport(disk, folder / std::format("frame-{}.json", at + 1), describe(kept[at], game));
            !written.isOk()) {
            return written;
        }
    }
    return {};
}
} // namespace RtxTool
