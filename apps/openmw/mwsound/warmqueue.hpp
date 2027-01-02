#pragma once

#include <functional>
#include <list>
#include <unordered_map>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/threads/thread.hpp>
#include <components/vfs/pathutil.hpp>

namespace Threads {
class ThreadSystem;
}

namespace VFS {
class Manager;
}

namespace MWSound {
class HeadCache;

// Warms likely sounds off the frame thread.
class WarmQueue {
public:
    WarmQueue(Threads::ThreadSystem& threads, const VFS::Manager& vfs, HeadCache& cache);
    ~WarmQueue();

    void enqueue(VFS::Path::Normalized path, bool urgent = false);

    void enqueueStreamed(VFS::Path::Normalized path);

private:
    struct Item {
        VFS::Path::Normalized mPath;
        bool mUrgent{};
        bool mWholeFile{};
    };

    void push(VFS::Path::Normalized path, bool urgent, bool wholeFile);
    void run() noexcept;

    const VFS::Manager& mVfs;
    HeadCache& mCache;
    Mutex mMutex{ "sound warmer" };
    Condition mCV;
    std::list<Item> mQueue;
    std::unordered_map<VFS::Path::Normalized, std::list<Item>::iterator, VFS::Path::Hash, std::equal_to<>> mQueued;
    bool mQuit = false;

    /// Last, so it is joined before what it reads goes.
    Threads::Thread mThread;
};
} // namespace MWSound
