#pragma once

#include <cstddef>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>

namespace Loading {
class Listener;

class Reporter {
public:
    void addTotal(std::size_t value);

    void addProgress(std::size_t value);

    void complete();

    void wait(Listener& listener) const;

private:
    std::size_t mProgress = 0;
    std::size_t mTotal = 0;
    bool mDone = false;
    mutable Mutex mMutex{ "loading reporter" };
    mutable Condition mUpdated;
};
} // namespace Loading
