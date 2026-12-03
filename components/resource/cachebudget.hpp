#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <vector>

namespace Resource
{
    /// A cache a `CacheBudget` holds to its bytes: it answers for its least recently used entry nothing outside it
    /// holds, and lets that entry go when told.
    class BudgetedCache
    {
    public:
        /// The use stamp of the least recently used entry nothing outside the cache holds, or nothing where every
        /// entry is held. Each held entry it passes on the way is in use, and moves to the front as just used.
        virtual std::optional<std::uint64_t> oldestUnheld() = 0;

        /// Lets go of the least recently used entry, where its stamp is still `used` and nothing holds it, and
        /// answers whether it did: another thread may have used it since `oldestUnheld` named it. Its value is kept
        /// until `destroyEvicted`, so whichever thread evicts destroys nothing.
        virtual bool evictOldest(std::uint64_t used) = 0;

        /// Destroys the values evicted since the last call, outside the cache's lock, and answers the bytes they
        /// held: the deriving worker's work (`CacheBudget::makeRoom`), never an inserting thread's, the frame's among
        /// them.
        virtual std::uint64_t destroyEvicted() = 0;

        BudgetedCache(const BudgetedCache&) = delete;
        BudgetedCache& operator=(const BudgetedCache&) = delete;

    protected:
        BudgetedCache() = default;
        ~BudgetedCache() = default;
    };

    /// When a cache's entries nothing holds go, of all the caches past the budget together
    /// (`docs/architecture.md`, "The navigator's tiles stand under the one budget and yield first").
    enum class EvictionTurn : std::uint8_t
    {
        /// Before every `ByUse` cache's, the least recently used of such caches first: entries cheap to bring back
        /// from where they are kept, as a navigator's tile is from its store.
        First,
        /// The least recently used first, across every `ByUse` cache.
        ByUse,
    };

    /// What the caches destroyed and took in between two asks (`CacheBudget::takeFlows`): what the heap's free memory
    /// is carried by between two reads of it (`SystemSampler`).
    struct CacheFlows
    {
        std::uint64_t mDestroyedBytes = 0;
        std::uint64_t mInsertedBytes = 0;
    };

    /// **The bytes the caches of what is read from files may keep between them**, and one least-recently-used
    /// order over all of them (`docs/architecture.md`, "Loading"): an entry anything outside its cache holds
    /// stays, and one nothing holds stays until the caches' bytes pass the budget, when whatever was used longest
    /// ago goes first, whichever cache it is in, after the caches that yield first (`EvictionTurn`) have nothing
    /// left to let go. The thread whose insertion passed the budget evicts as many bytes
    /// as it added, so no frame absorbs a whole cache's eviction, and the worker that derives the budget destroys
    /// what went, so no frame absorbs a destruction either.
    class CacheBudget
    {
    public:
        /// The memory the system has left that the caches leave alone, as the content preparation keeps 1 GiB: room
        /// for what the rest of the game takes in the second before the budget is derived again.
        static constexpr std::uint64_t sReserveBytes = std::uint64_t{ 1 } << 30;

        /// A budget nothing passes, which keeps everything: where the system states no memory, and for a test.
        static constexpr std::uint64_t sUnbounded = std::numeric_limits<std::uint64_t>::max();

        /// What the caches may hold, where they hold `held`, the system leaves the process `available` beside it, and
        /// the process's heap keeps `heapFree` it took and holds free: all three, less `sReserveBytes`; `sUnbounded`
        /// where the system states no memory. The heap's free memory is the process's own to take again, which the
        /// system counts as taken. Derived again as the system's memory moves, so whatever else takes it — the rest
        /// of the process, a device that shares the system's memory, another program — leaves the caches that much
        /// less.
        static std::uint64_t derive(std::optional<std::uint64_t> available, std::uint64_t held, std::uint64_t heapFree);

        explicit CacheBudget(std::uint64_t bytes);
        ~CacheBudget();

        CacheBudget(const CacheBudget&) = delete;
        CacheBudget& operator=(const CacheBudget&) = delete;

        /// `cache` is held to this budget until it `leave`s, which it does before it is destroyed, its entries
        /// going in `turn`.
        void join(BudgetedCache& cache, EvictionTurn turn);
        void leave(BudgetedCache& cache);

        /// The next use stamp, later than every stamp before it.
        std::uint64_t stamp() { return mStamp.fetch_add(1, std::memory_order_relaxed) + 1; }

        /// A cache now holds `bytes` more. Counted under the cache's own lock in the step that puts the entry in, as
        /// `remove` is in the step that takes it out, so the budget never hears of an entry's going before its
        /// coming.
        void add(std::uint64_t bytes)
        {
            mHeld.fetch_add(bytes, std::memory_order_relaxed);
            mInserted.fetch_add(bytes, std::memory_order_relaxed);
        }

        /// A cache let `bytes` go.
        void remove(std::uint64_t bytes);

        /// A cache destroyed `bytes` it had let go of, apart from `destroyEvicted`: an entry its remover dropped.
        void noteDestroyed(std::uint64_t bytes) { mDestroyed.fetch_add(bytes, std::memory_order_relaxed); }

        /// What the caches destroyed and took in since the last ask.
        CacheFlows takeFlows();

        /// Evicts the least recently used entries nothing holds while the caches hold more than the budget, `bytes`
        /// of them at the most, which is what the thread that put an entry of `bytes` in calls once it has let go of
        /// its cache's lock: no insertion, the frame's among them, evicts a whole excess. Nothing where the last look
        /// found everything in use and no `makeRoom` has come since, **and nothing where another thread is evicting**:
        /// an insertion never waits out the arbiter's whole eviction, which makes the room it would have.
        void makeRoomForInsertion(std::uint64_t bytes);

        /// Looks for room where the caches stand past the budget, lets the next insertion look again, and destroys what
        /// every eviction since the last let go of: called once the caches have updated, when what they held may have
        /// been let go, by the worker that derives the budget. Outside every cache's lock.
        void makeRoom();

        /// Destroys what every eviction since the last call let go of, outside every cache's lock: `makeRoom`'s last
        /// step, and alone before the system's memory is read for the budget, since an evicted value still alive is
        /// in no term of `derive` — not held, not free on the heap, not the system's to give.
        void destroyEvicted();

        /// What the caches hold, held or not.
        std::uint64_t getHeld() const { return mHeld.load(std::memory_order_relaxed); }

        /// Whether the caches stand within the budget: what a guess at what is needed next, a preload, is made
        /// against. Past it, everything they hold is in use and an eviction found nothing to let go.
        bool hasRoom() const { return getHeld() < getBytes(); }

        /// The budget: what the system's memory derives, less the device's claim, held to the limit. Derived at each
        /// ask from the three, each set alone, so no stored figure goes stale between two of them.
        std::uint64_t getBytes() const;

        /// How many looks for room found everything in use past the budget: a run's measure of how often its
        /// content wanted more than the budget, which on a machine short of memory is the expected state and not a
        /// fault to log.
        std::size_t getStarvedLooks() const { return mStarvedLooks.load(std::memory_order_relaxed); }

        /// The budget the system's memory derives (`derive`), from which the device's claim and the limit are taken.
        /// Makes room at once.
        void setBytes(std::uint64_t bytes);

        /// Holds the budget to `bytes` where the system would leave more, or lets it follow the system again: what a
        /// run that asks how a machine short of memory loads does (`MWRender::RunSetup::mCacheBudget`). Makes room at
        /// once.
        void limit(std::optional<std::uint64_t> bytes);

        /// **What a device whose memory is the system's claims of the budget**: memory it gave back lately and is
        /// likely to take again, which the caches leave it (`docs/architecture.md`, "On a unified device the device
        /// and the caches split the system's memory"). Without it every block the device gave back was the caches'
        /// the next second, and the device's room fell after it. Told by the arbiter's tick (`MemoryArbiter`); the room
        /// it makes is made by the next look (`makeRoom`, `makeRoomForInsertion`), never on a frame.
        void yieldTo(std::uint64_t claim);

    private:
        /// A cache held to the budget, and what a look for room learned of it.
        struct Member
        {
            BudgetedCache* mCache = nullptr;
            EvictionTurn mTurn = EvictionTurn::ByUse;

            /// Its least recently used unheld entry's stamp, within one look: asked once as the look starts and again
            /// only after an eviction from it, where each eviction asked every cache again.
            std::optional<std::uint64_t> mOldest{};

            /// Whether its every entry was held when last asked: not asked again until the next `makeRoom`, since a
            /// cache of nothing but held entries answers by stamping each one, 2.5 million stamps for 500 evictions
            /// beside 5,000 held templates.
            bool mAllHeld = false;
        };

        /// Evicts toward the budget, `most` bytes at the most. Under `mEvicting`.
        void evictToBudget(std::uint64_t most);

        std::atomic<std::uint64_t> mHeld = 0;
        std::atomic<std::uint64_t> mStamp = 0;
        std::atomic<std::uint64_t> mDerived;
        std::atomic<std::uint64_t> mLimit = sUnbounded;
        std::atomic<std::uint64_t> mClaim = 0;
        std::atomic<std::uint64_t> mInserted = 0;
        std::atomic<std::uint64_t> mDestroyed = 0;

        /// **Two locks, so that no insertion waits on a destruction.** `mEvicting` is held by the one thread that
        /// looks for room, which an insertion only tries; `mMembersMutex` is held shared by a look and by the
        /// destruction of what was evicted, and alone by a cache that joins or leaves. A member's `mOldest` and
        /// `mAllHeld` are the evicting thread's, under `mEvicting`. `mEvicting` first, then the members, then a
        /// member's own lock, never the other way.
        std::mutex mEvicting;
        std::shared_mutex mMembersMutex;
        std::vector<Member> mMembers;

        /// Whether the last eviction found everything in use past the budget. Until the next `makeRoom`, an
        /// insertion does not look again: a look walks every entry of every cache, and on a machine whose content is
        /// all in use past the budget each insertion would.
        std::atomic<bool> mStarved = false;
        std::atomic<std::size_t> mStarvedLooks = 0;
    };
}
