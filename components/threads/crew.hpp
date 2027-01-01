#pragma once

#include <cstddef>
#include <thread>
#include <utility>
#include <vector>

namespace Threads {
class ThreadSystem;

/// The threads of one batch, as `Thread` is one: **all asked to stop before the first is joined**, or each would wait
/// out the turn of every hand joined ahead of it.
class Crew {
public:
    Crew() = default;

    ~Crew() { requestStop(); }

    Crew(const Crew&) = delete;
    Crew& operator=(const Crew&) = delete;
    Crew(Crew&&) noexcept = default;

    Crew& operator=(Crew&& other) noexcept {
        if (this != &other) {
            requestStop();
            mThreads = std::move(other.mThreads);
        }
        return *this;
    }

    void requestStop() {
        for (std::jthread& thread : mThreads) {
            thread.request_stop();
        }
    }

private:
    friend class ThreadSystem;

    explicit Crew(std::vector<std::jthread>&& threads)
        : mThreads(std::move(threads)) {}

    std::vector<std::jthread> mThreads;
};
} // namespace Threads
