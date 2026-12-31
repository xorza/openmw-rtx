#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>
#include <vector>

#include <components/platform/process.hpp>
#include <components/platform/thread.hpp>

namespace Threads {
/// How many threads a batch runs on.
enum class Hands : std::uint8_t {
    /// One for each processor, the caller among them.
    Every,

    /// All but one, and at least one: work behind a loading screen, which the main thread draws.
    AllButOne,

    /// Half of them, and at least one: work behind a running game, which keeps the other half.
    Half,
};

/// How many threads that is for `count` indices, of which none takes more than one hand: none for none.
inline std::size_t countHands(const Hands hands, const std::size_t count) {
    const std::size_t cpus = Platform::Process::usableCpuCount();
    std::size_t most = cpus;
    switch (hands) {
        case Hands::Every:
            break;
        case Hands::AllButOne:
            most = cpus - 1;
            break;
        case Hands::Half:
            most = cpus / 2;
            break;
    }
    return std::min(std::max<std::size_t>(most, 1), count);
}

/// Runs `body(index)` for every index below `count`, over as many hands as there is work for, the
/// calling thread among them, and comes back when the last of them is done. One shot. A hand takes the
/// next index whenever it is free. The first exception is rethrown and every index is still attempted,
/// because a caller that asked for a batch wants to know about the batch. Each hand gets its own copy of
/// both callables, as the standard's parallel algorithms do.
///
/// @param name what the hands' threads are called, numbered from one; the caller keeps its own.
/// @param hands how many threads the batch may take.
/// @param stop where a stop asked of the caller's thread reaches: no hand takes another index once it is
///        asked, and the batch comes back with what was done.
/// @param equip what each hand holds for as long as it runs, built and destroyed on that hand's own
///        thread — how a backend files a validation message under the thread that asked for the work.
///        What it throws is kept as a body's is, and that hand takes no index.
template <class Equip, class Body>
void runInParallel(
    std::string_view name,
    const std::size_t count,
    const Hands hands,
    const std::stop_token& stop,
    Equip equip,
    const Body& body
) {
    if (count == 0) {
        return;
    }

    std::atomic<std::size_t> next{ 0 };
    std::mutex kept;
    std::exception_ptr failed;

    const auto keep = [&] {
        const std::scoped_lock hold(kept);
        if (failed == nullptr) {
            failed = std::current_exception();
        }
    };

    const auto hand = [&next, &keep, &stop, count](Equip ownEquip, Body ownBody) {
        try {
            // Held for the hand's whole run and read by nothing: what it is for is its life.
            [[maybe_unused]] const auto held = ownEquip();

            for (std::size_t index = next++; index < count && !stop.stop_requested(); index = next++) {
                try {
                    ownBody(index);
                } catch (...) {
                    keep();
                }
            }
        } catch (...) {
            keep();
        }
    };

    {
        const std::size_t taken = countHands(hands, count);

        std::vector<std::jthread> others;
        others.reserve(taken - 1);
        for (std::size_t at = 1; at < taken; ++at) {
            others.push_back(Platform::startThread(std::format("{} {}", name, at), [&hand, equip, body] {
                hand(equip, body);
            }));
        }

        hand(equip, body);
    }

    if (failed != nullptr) {
        std::rethrow_exception(failed);
    }
}
} // namespace Threads
