#include <mutex>
#include <shared_mutex>
#include <thread>

#include <gtest/gtest.h>

#include <components/common/locking/mutex.hpp>

namespace Common {
namespace {
/// Whether another thread gets `mutex`, alone or shared, and lets it go again.
template <class Mutex>
bool isFreeToAnother(Mutex& mutex) {
    bool taken = false;
    std::jthread([&] {
        taken = mutex.try_lock();
        if (taken) {
            mutex.unlock();
        }
    }).join();
    return taken;
}

bool isSharedWithAnother(SharedMutex& mutex) {
    bool taken = false;
    std::jthread([&] {
        taken = mutex.try_lock_shared();
        if (taken) {
            mutex.unlock_shared();
        }
    }).join();
    return taken;
}

/// **A named mutex locks as the standard's own does**, through the standard's guards, and says its name.
TEST(NamedMutexTest, eachKindLocksAsItsStandardOne) {
    Mutex plain("plain");
    EXPECT_EQ(plain.getName().getText(), "plain");
    {
        const std::scoped_lock lock(plain);
        EXPECT_FALSE(isFreeToAnother(plain));
    }
    EXPECT_TRUE(isFreeToAnother(plain));

    RecursiveMutex recursive("recursive");
    {
        const std::scoped_lock outer(recursive);
        {
            const std::scoped_lock inner(recursive);
        }
        EXPECT_FALSE(isFreeToAnother(recursive)) << "the outer hold stands past the inner one's end";
    }
    EXPECT_TRUE(isFreeToAnother(recursive));

    SharedMutex shared("shared");
    {
        const std::shared_lock lock(shared);
        EXPECT_TRUE(isSharedWithAnother(shared));
        EXPECT_FALSE(isFreeToAnother(shared));
    }
    {
        const std::unique_lock lock(shared);
        EXPECT_FALSE(isSharedWithAnother(shared));
    }
    EXPECT_TRUE(isFreeToAnother(shared));
}
} // namespace
} // namespace Common
