#pragma once

#include <cassert>
#include <concepts>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>

namespace Rtx
{
    /// **A few of `T`, made as first asked for and lent one a caller**: a caller past them waits for one to come back.
    /// What several threads derive with at once where each needs a worker of its own, a preprocessor or a reader,
    /// and the threads are not this pool's to count.
    ///
    /// **A lease gives its place back however it ends** (C++ Core Guidelines R.1, E.6): taken and given around the
    /// work by hand, a throw between the two left the place counted for good, and after as many throws as the pool
    /// holds every caller waited for ever. What a lease held as an exception unwound is destroyed and not lent
    /// again: the work that threw left it half way.
    template <class T>
    class LeasedPool
    {
    public:
        /// One of the pool's, the holder's alone until this goes.
        class Lease
        {
        public:
            Lease(Lease&& other) noexcept
                : mPool(std::exchange(other.mPool, nullptr))
                , mHeld(std::move(other.mHeld))
                , mUnwindingAtTake(other.mUnwindingAtTake)
            {
            }

            Lease(const Lease&) = delete;
            Lease& operator=(const Lease&) = delete;
            Lease& operator=(Lease&&) = delete;

            ~Lease()
            {
                if (mPool != nullptr)
                    mPool->giveBack(std::move(mHeld), std::uncaught_exceptions() > mUnwindingAtTake);
            }

            T& operator*() const { return *mHeld; }
            T* operator->() const { return mHeld.get(); }

        private:
            friend class LeasedPool;

            Lease(LeasedPool& pool, std::unique_ptr<T> held)
                : mPool(&pool)
                , mHeld(std::move(held))
            {
            }

            LeasedPool* mPool;
            std::unique_ptr<T> mHeld;

            /// The exceptions in flight as it was taken: more as it goes is one thrown while it was held.
            std::int32_t mUnwindingAtTake = std::uncaught_exceptions();
        };

        /// @param most how many it lends at once, one at least.
        explicit LeasedPool(const std::size_t most)
            : mMost(most)
        {
            assert(most >= 1 && "a pool that lends nothing");
            mFree.reserve(most);
        }

        ~LeasedPool() { assert(mOut == 0 && "a pool outlived by a lease of it"); }

        LeasedPool(const LeasedPool&) = delete;
        LeasedPool& operator=(const LeasedPool&) = delete;

        /// One of the pool's, waiting while `most` are out. `make` makes one where none made before is free, outside
        /// the lock, and a throw from it frees the place it was to fill.
        template <std::invocable Make>
            requires std::convertible_to<std::invoke_result_t<Make&>, std::unique_ptr<T>>
        [[nodiscard]] Lease take(Make make)
        {
            std::unique_ptr<T> held;
            {
                std::unique_lock lock(mMutex);
                mFreed.wait(lock, [&] { return mOut < mMost; });
                ++mOut;
                if (!mFree.empty())
                {
                    held = std::move(mFree.back());
                    mFree.pop_back();
                }
            }
            if (held == nullptr)
            {
                try
                {
                    held = make();
                }
                catch (...)
                {
                    giveBack(nullptr, true);
                    throw;
                }
            }
            return Lease(*this, std::move(held));
        }

    private:
        /// Takes a place back, and `held` with it for the next caller unless the work that held it threw.
        void giveBack(std::unique_ptr<T> held, const bool unwinding) noexcept
        {
            {
                const std::scoped_lock lock(mMutex);
                assert(mOut > 0 && "a place given back that was not out");
                --mOut;
                // Room reserved for every one the pool lends, so this allocates nothing.
                if (!unwinding)
                    mFree.push_back(std::move(held));
            }
            mFreed.notify_one();
        }

        const std::size_t mMost;
        std::mutex mMutex;
        std::condition_variable mFreed;
        std::vector<std::unique_ptr<T>> mFree;
        std::size_t mOut = 0;
    };
}
