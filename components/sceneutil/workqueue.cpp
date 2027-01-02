#include "workqueue.hpp"

#include <cstddef>
#include <numeric>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/debug/debuglog.hpp>
#include <components/threads/threadsystem.hpp>

namespace SceneUtil {

void WorkItem::waitTillDone() {
    if (mDone) {
        return;
    }

    std::unique_lock lock(mMutex);
    mCondition.wait(lock, [&] { return mDone.load(); });
}

void WorkItem::signalDone() {
    {
        std::unique_lock lock(mMutex);
        mDone = true;
    }
    mCondition.notifyAll();
}

bool WorkItem::isDone() const {
    return mDone;
}

WorkQueue::WorkQueue(Threads::ThreadSystem& threads, std::size_t workerThreads)
    : mThreadSystem(threads) {
    start(workerThreads);
}

WorkQueue::~WorkQueue() {
    stop();
}

void WorkQueue::start(std::size_t workerThreads) {
    {
        const std::scoped_lock lock(mMutex);
        mIsReleased = false;
    }
    while (mThreads.size() < workerThreads) {
        mThreads.emplace_back(std::make_unique<WorkThread>(mThreadSystem, *this));
    }
}

void WorkQueue::stop() {
    {
        std::unique_lock lock(mMutex);
        while (!mQueue.empty()) {
            mQueue.pop_back();
        }
        mIsReleased = true;
        mCondition.notifyAll();
    }

    mThreads.clear();
}

void WorkQueue::addWorkItem(std::shared_ptr<WorkItem> item, bool front) {
    if (item->isDone()) {
        Log(Debug::Error) << "Error: trying to add a work item that is already completed";
        return;
    }

    std::unique_lock lock(mMutex);
    if (front) {
        mQueue.push_front({ .mItem = std::move(item) });
    } else {
        mQueue.push_back({ .mItem = std::move(item) });
    }
    mCondition.notifyOne();
}

std::shared_ptr<WorkItem> WorkQueue::removeWorkItem() {
    std::unique_lock lock(mMutex);
    mCondition.wait(lock, [&] { return !mQueue.empty() || mIsReleased; });
    if (!mQueue.empty()) {
        const Queued taken = std::move(mQueue.front());
        mQueue.pop_front();
        lock.unlock();
        Common::noteTaken("work queue", taken.mAsked);
        return taken.mItem;
    }
    return nullptr;
}

std::size_t WorkQueue::getNumItems() const {
    std::unique_lock lock(mMutex);
    return mQueue.size();
}

std::size_t WorkQueue::getNumActiveThreads() const {
    return std::accumulate(mThreads.begin(), mThreads.end(), 0u, [](auto r, const auto& t) {
        return r + t->isActive();
    });
}

WorkThread::WorkThread(Threads::ThreadSystem& threads, WorkQueue& workQueue)
    : mWorkQueue(&workQueue)
    , mActive(false)
    , mThread(threads.start("work queue", Threads::Priority::Normal, [this] { run(); })) {}

void WorkThread::run() {
    while (true) {
        std::shared_ptr<WorkItem> item = mWorkQueue->removeWorkItem();
        if (!item) {
            return;
        }
        mActive = true;
        {
            const Common::WorkScope worked(Common::Doing::Turn, "work queue");
            item->doWork();
        }
        item->signalDone();
        mActive = false;
    }
}

bool WorkThread::isActive() const {
    return mActive;
}

} // namespace SceneUtil
