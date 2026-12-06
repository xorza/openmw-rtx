#include "cachebudget.hpp"

#include <algorithm>
#include <cassert>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace Resource
{
    std::uint64_t CacheBudget::derive(
        const std::optional<std::uint64_t> available, const std::uint64_t held, const std::uint64_t heapFree)
    {
        if (!available.has_value())
            return sUnbounded;
        const std::uint64_t room = *available + held + heapFree;
        return room - std::min(room, sReserveBytes);
    }

    CacheBudget::CacheBudget(std::uint64_t bytes)
        : mDerived(bytes)
    {
    }

    std::uint64_t CacheBudget::getBytes() const
    {
        const std::uint64_t derived = mDerived.load(std::memory_order_relaxed);
        const std::uint64_t left = derived - std::min(derived, mClaim.load(std::memory_order_relaxed));
        return std::min(left, mLimit.load(std::memory_order_relaxed));
    }

    CacheBudget::~CacheBudget()
    {
        assert(mMembers.empty() && "a cache outlived the budget it was held to");
    }

    void CacheBudget::join(BudgetedCache& cache, const EvictionTurn turn)
    {
        const std::scoped_lock lock(mMembersMutex);
        assert(std::ranges::find(mMembers, &cache, &Member::mCache) == mMembers.end()
            && "a cache joined its budget twice");
        mMembers.push_back(Member{ .mCache = &cache, .mTurn = turn });
    }

    void CacheBudget::leave(BudgetedCache& cache)
    {
        const std::scoped_lock lock(mMembersMutex);
        const auto found = std::ranges::find(mMembers, &cache, &Member::mCache);
        assert(found != mMembers.end() && "a cache left a budget it never joined");
        mMembers.erase(found);
    }

    void CacheBudget::makeRoomForInsertion(const std::uint64_t bytes)
    {
        if (getHeld() <= getBytes() || mStarved.load(std::memory_order_relaxed))
            return;
        const std::unique_lock evicting(mEvicting, std::try_to_lock);
        if (evicting.owns_lock())
            evictToBudget(bytes);
    }

    void CacheBudget::makeRoom()
    {
        {
            const std::scoped_lock evicting(mEvicting);
            mStarved.store(false, std::memory_order_relaxed);
            {
                const std::shared_lock members(mMembersMutex);
                for (Member& member : mMembers)
                    member.mAllHeld = false;
            }
            if (getHeld() > getBytes())
                evictToBudget(sUnbounded);
        }
        destroyEvicted();
    }

    void CacheBudget::destroyEvicted()
    {
        const std::shared_lock members(mMembersMutex);
        std::uint64_t destroyed = 0;
        for (const Member& member : mMembers)
            destroyed += member.mCache->destroyEvicted();
        noteDestroyed(destroyed);
    }

    CacheFlows CacheBudget::takeFlows()
    {
        return CacheFlows{ .mDestroyedBytes = mDestroyed.exchange(0, std::memory_order_relaxed),
            .mInsertedBytes = mInserted.exchange(0, std::memory_order_relaxed) };
    }

    void CacheBudget::remove(std::uint64_t bytes)
    {
        [[maybe_unused]] const std::uint64_t before = mHeld.fetch_sub(bytes, std::memory_order_relaxed);
        assert(before >= bytes && "a cache let go of more than it held");
    }

    void CacheBudget::setBytes(std::uint64_t bytes)
    {
        mDerived.store(bytes, std::memory_order_relaxed);
        makeRoom();
    }

    void CacheBudget::limit(std::optional<std::uint64_t> bytes)
    {
        mLimit.store(bytes.value_or(sUnbounded), std::memory_order_relaxed);
        makeRoom();
    }

    void CacheBudget::yieldTo(std::uint64_t claim)
    {
        mClaim.store(claim, std::memory_order_relaxed);
    }

    void CacheBudget::evictToBudget(const std::uint64_t most)
    {
        const std::shared_lock members(mMembersMutex);

        // What went is read off what the caches hold, which another thread's insertion may raise meanwhile: then
        // what went reads as less than it is, and this look evicts more than `most`, never past the budget.
        const std::uint64_t before = getHeld();
        const auto evicted = [&] {
            const std::uint64_t now = getHeld();
            return before > now ? before - now : 0;
        };
        const auto ask = [](Member& member) {
            member.mOldest = member.mCache->oldestUnheld();
            member.mAllHeld = !member.mOldest.has_value();
        };
        for (Member& member : mMembers)
        {
            member.mOldest = std::nullopt;
            if (!member.mAllHeld)
                ask(member);
        }

        // An eviction fails where its entry was used since its cache was asked, which moved it to the front: a
        // race, and more than four a cache in a row end the look rather than spin on it.
        const std::size_t failuresMax = 4 * mMembers.size();
        std::size_t failures = 0;
        while (getHeld() > getBytes() && evicted() < most && failures <= failuresMax)
        {
            const auto goesBefore = [](const Member& one, const Member& other) {
                return std::pair(one.mTurn, *one.mOldest) < std::pair(other.mTurn, *other.mOldest);
            };
            Member* oldest = nullptr;
            for (Member& member : mMembers)
                if (member.mOldest.has_value() && (oldest == nullptr || goesBefore(member, *oldest)))
                    oldest = &member;

            if (oldest == nullptr)
            {
                mStarved.store(true, std::memory_order_relaxed);
                mStarvedLooks.fetch_add(1, std::memory_order_relaxed);
                return;
            }

            if (oldest->mCache->evictOldest(*oldest->mOldest))
                failures = 0;
            else
                ++failures;
            ask(*oldest);
        }
    }
}
