#include "crashstands.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadstand.hpp>

namespace Crash {
namespace {
using Common::Doing;
using Common::ThreadStand;

/// What is told of a thread, in the order of the report. The bytes come out of another process, so an unknown one is
/// nothing.
enum class Stands : std::uint8_t { Lock, Call, Wait, Nothing };

Stands standsOf(const ThreadStand& stand) {
    if (stand.mSince == 0) {
        return Stands::Nothing;
    }
    switch (stand.mDoing) {
        case Doing::Lock:
            return Stands::Lock;
        case Doing::Call:
            return Stands::Call;
        case Doing::Wait:
            return Stands::Wait;
        case Doing::Turn:
        case Doing::Batch:
        case Doing::Queued:
        case Doing::Full:
        case Doing::BehindIdle:
        case Doing::BehindCall:
            break;
    }
    return Stands::Nothing;
}

/// What makes two threads one line.
auto alike(const ThreadStand& stand, const std::uint64_t drawing) {
    const Stands stands = standsOf(stand);
    const bool isSomething = stands != Stands::Nothing;
    return std::tuple(
        stand.mThread != drawing, stands, std::string_view(stand.mRole), stand.mIsIdle,
        isSomething ? std::string_view(stand.mWhat) : std::string_view(),
        isSomething ? std::string_view(stand.mBy) : std::string_view(), isSomething ? stand.mByThread : 0
    );
}

void describeStand(const ThreadStand& stand, const double seconds, std::string& into) {
    const auto out = std::back_inserter(into);
    const std::string_view what(stand.mWhat);
    const std::string_view by(stand.mBy);
    switch (standsOf(stand)) {
        case Stands::Lock:
            std::format_to(out, "waited {:.1f} s for the lock \"{}\"", seconds, what);
            if (!by.empty()) {
                std::format_to(out, ", held by thread {} \"{}\"", stand.mByThread, by);
            }
            return;
        case Stands::Call:
            std::format_to(out, "stood {:.1f} s in the call \"{}\"", seconds, what);
            return;
        case Stands::Wait:
            std::format_to(out, "waited {:.1f} s for \"{}\"", seconds, what);
            if (!by.empty() && by != what) {
                std::format_to(out, " of \"{}\"", by);
            }
            return;
        case Stands::Nothing:
            into += "ran, or stood in nothing that is noted";
            return;
    }
}
} // namespace

std::vector<std::string> describeStands(
    const std::span<const std::byte> table,
    const std::uint64_t drawing,
    const std::chrono::steady_clock::time_point now
) {
    std::vector<std::string> lines;
    std::array<ThreadStand, Common::ThreadSlot::sMost> stands{};
    if (table.size() != sizeof(stands)) {
        return lines;
    }
    std::memcpy(stands.data(), table.data(), table.size());
    for (ThreadStand& stand : stands) {
        stand.mRole[ThreadStand::sRoleRoom - 1] = '\0';
        stand.mWhat[ThreadStand::sWhatRoom - 1] = '\0';
        stand.mBy[ThreadStand::sRoleRoom - 1] = '\0';
    }
    const auto gone = std::ranges::remove(stands, std::uint64_t{ 0 }, &ThreadStand::mThread);
    const std::span alive(stands.begin(), gone.begin());
    // The one that stood the longest first of its line.
    std::ranges::sort(alive, {}, [&](const ThreadStand& stand) {
        return std::tuple(alike(stand, drawing), stand.mSince, stand.mThread);
    });

    for (std::size_t from = 0; from < alive.size();) {
        const ThreadStand& first = alive[from];
        std::size_t to = from + 1;
        while (to < alive.size() && alike(alive[to], drawing) == alike(first, drawing)) {
            ++to;
        }
        std::string line = to - from > 1 ? std::format("{} threads \"{}\"", to - from, first.mRole)
                                         : std::format("thread {} \"{}\"", first.mThread, first.mRole);
        line += first.mThread == drawing ? ", which draws, " : first.mIsIdle ? ", at idle priority, " : " ";
        const auto since = std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(first.mSince));
        describeStand(first, Common::millisecondsOf(now - since) / 1000.0, line);
        lines.push_back(std::move(line));
        from = to;
    }
    return lines;
}
} // namespace Crash
