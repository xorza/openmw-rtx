#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <deque>
#include <memory>
#include <vector>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/threads/thread.hpp>

namespace Threads {
class ThreadSystem;
}

namespace SceneUtil {

class WorkItem {
public:
    virtual ~WorkItem() = default;

    /// Override in a derived WorkItem to perform actual work.
    virtual void doWork() {}

    bool isDone() const;

    /// Wait until the work is completed. Usually called from the main thread.
    void waitTillDone();

    /// Internal use by the WorkQueue.
    void signalDone();

    /// Set abort flag in order to return from doWork() as soon as possible. May not be respected by all WorkItems.
    virtual void abort() {}

private:
    std::atomic_bool mDone{ false };
    Mutex mMutex{ "work item" };
    Condition mCondition;
};

class WorkThread;

/// @brief A work queue that users can push work items onto, to be completed by one or more background threads.
/// @note Work items will be processed in the order that they were given in, however
/// if multiple work threads are involved then it is possible for a later item to complete before earlier items.
class WorkQueue {
public:
    /// @param threads what its workers are started by, which outlives this.
    WorkQueue(Threads::ThreadSystem& threads, std::size_t workerThreads);
    ~WorkQueue();

    void start(std::size_t workerThreads);

    void stop();

    /// Add a new work item to the back of the queue.
    /// @par The work item's waitTillDone() method may be used by the caller to wait until the work is complete.
    /// @param front If true, add item to the front of the queue. If false (default), add to the back.
    void addWorkItem(std::shared_ptr<WorkItem> item, bool front = false);

    /// Get the next work item from the front of the queue. If the queue is empty, waits until a new item is added.
    /// If the workqueue is in the process of being destroyed, may return nullptr.
    /// @par Used internally by the WorkThread.
    std::shared_ptr<WorkItem> removeWorkItem();

    std::size_t getNumItems() const;

    std::size_t getNumActiveThreads() const;

private:
    Threads::ThreadSystem& mThreadSystem;

    bool mIsReleased = false;

    struct Queued {
        std::shared_ptr<WorkItem> mItem;
        std::chrono::steady_clock::time_point mAsked = std::chrono::steady_clock::now();
    };

    std::deque<Queued> mQueue;

    mutable Mutex mMutex{ "work queue" };
    Condition mCondition;

    std::vector<std::unique_ptr<WorkThread>> mThreads;
};

/// Internally used by WorkQueue.
class WorkThread {
public:
    WorkThread(Threads::ThreadSystem& threads, WorkQueue& workQueue);

    bool isActive() const;

private:
    WorkQueue* mWorkQueue;
    std::atomic<bool> mActive;

    /// Last, so it is joined before what it reads goes.
    Threads::Thread mThread;

    void run();
};

} // namespace SceneUtil
