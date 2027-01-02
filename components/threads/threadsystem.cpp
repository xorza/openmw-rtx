#include "threadsystem.hpp"

#include <algorithm>
#include <cassert>

#include <components/debug/debuglog.hpp>

namespace Threads {
ThreadSystem::ThreadSystem(const std::size_t cpus)
    : mCpus(cpus) {
    assert(cpus >= 1 && "a process with no CPU");
}

ThreadSystem::~ThreadSystem() {
    assert(mRunning.load(std::memory_order_acquire) == 0 && "a thread outlived what started it");
}

std::size_t ThreadSystem::countHands(const Hands hands, const std::size_t count) const {
    std::size_t most = mCpus;
    switch (hands) {
        case Hands::Every:
            break;
        case Hands::AllButOne:
            most = mCpus - 1;
            break;
        case Hands::Half:
            most = mCpus / 2;
            break;
    }
    return std::min(std::max<std::size_t>(most, 1), count);
}

void ThreadSystem::takePriority(const Priority priority) {
    if (priority == Priority::Normal) {
        return;
    }
    if (const std::error_code refused = Platform::lowerThisThreadToIdle()) {
        Log(Debug::Warning) << "The thread \"" << Platform::nameOfThisThread()
                            << "\" stays at normal priority: " << refused.message();
    }
}
} // namespace Threads
