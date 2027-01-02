#include "reporter.hpp"

#include <cstddef>
#include <mutex>
#include <optional>

#include "loadinglistener.hpp"

namespace Loading {
void Reporter::addTotal(std::size_t value) {
    const std::scoped_lock lock(mMutex);
    mTotal += value;
    mUpdated.notifyAll();
}

void Reporter::addProgress(std::size_t value) {
    const std::scoped_lock lock(mMutex);
    mProgress += value;
    mUpdated.notifyAll();
}

void Reporter::complete() {
    const std::scoped_lock lock(mMutex);
    mDone = true;
    mUpdated.notifyAll();
}

void Reporter::wait(Listener& listener) const {
    std::unique_lock lock(mMutex);
    while (!mDone) {
        listener.setProgressRange(mTotal);
        listener.setProgress(mProgress);
        mUpdated.waitForAny(lock, std::nullopt);
    }
}
} // namespace Loading
