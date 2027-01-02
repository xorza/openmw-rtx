#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <unordered_set>

#include <BulletCollision/CollisionDispatch/btCollisionWorld.h>

#include <components/common/locking/mutex.hpp>
#include <components/debug/framestats.hpp>
#include <components/threads/thread.hpp>

#include "budgetmeasurement.hpp"
#include "physicssystem.hpp"
#include "ptrholder.hpp"

namespace Threads {
class ThreadSystem;
}

namespace MWPhysics {
class Barrier;
}

namespace MWPhysics {
enum class LockingPolicy {
    NoLocks,
    ExclusiveLocksOnly,
    AllowSharedLocks,
};

/// Where a holder is shown `timeAccum` of a step's `physicsDt` past the earlier of its last two steps.
Measures::WorldPosition interpolateMovements(const PtrHolder& ptr, float timeAccum, float physicsDt);

/// How a frame's share of the physics was split.
struct PhysicsSteps {
    std::uint32_t mTaken = 0;

    /// What the time that passed asked for: more than were taken where the steps cost more than the frame has, and then
    /// those taken were longer.
    std::uint32_t mDue = 0;

    /// Whether what a step costs was measured, and not the guess a teleport leaves, which allows one step.
    bool mIsMeasured = true;
};

class PhysicsTaskScheduler {
public:
    PhysicsTaskScheduler(Threads::ThreadSystem& threads, float physicsDt, btCollisionWorld* collisionWorld);
    ~PhysicsTaskScheduler();

    /// @brief move actors taking into account desired movements and collisions
    /// @param numSteps how much simulation step to run
    /// @param timeAccum accumulated time from previous run to interpolate movements
    /// @param actorsData per actor data needed to compute new positions
    /// @return new position of each actor
    PhysicsSteps applyQueuedMovements(
        float& timeAccum,
        std::vector<Simulation>& simulations,
        Debug::FrameClock::time_point statsEpoch,
        std::uint32_t frameNumber,
        Debug::FrameStats& stats
    );

    void resetSimulation(const ActorMap& actors);

    // Scripted collisions expire once per render frame, including frames with no physics step.
    void advanceCollisionFrame() { mCollisionFrame.fetch_add(1, std::memory_order_relaxed); }

    std::uint32_t getCollisionFrame() const { return mCollisionFrame.load(std::memory_order_relaxed); }

    // Thread safe wrappers
    void rayTest(
        const btVector3& rayFromWorld,
        const btVector3& rayToWorld,
        btCollisionWorld::RayResultCallback& resultCallback
    ) const;
    void convexSweepTest(
        const btConvexShape* castShape,
        const btTransform& from,
        const btTransform& to,
        btCollisionWorld::ConvexResultCallback& resultCallback
    ) const;
    void contactTest(btCollisionObject* colObj, btCollisionWorld::ContactResultCallback& resultCallback);
    std::optional<btVector3> getHitPoint(const btTransform& from, btCollisionObject* target);
    void aabbTest(const btVector3& aabbMin, const btVector3& aabbMax, btBroadphaseAabbCallback& callback);
    void getAabb(const btCollisionObject* obj, btVector3& min, btVector3& max);
    void setCollisionFilterMask(btCollisionObject* collisionObject, std::int32_t collisionFilterMask);
    void addCollisionObject(
        btCollisionObject* collisionObject,
        std::int32_t collisionFilterGroup,
        std::int32_t collisionFilterMask
    );
    void removeCollisionObject(btCollisionObject* collisionObject);
    void updateSingleAabb(const std::shared_ptr<PtrHolder>& ptr, bool immediate = false);
    bool getLineOfSight(const std::shared_ptr<Actor>& actor1, const std::shared_ptr<Actor>& actor2);
    void debugDraw();
    void* getUserPointer(const btCollisionObject* object) const;
    void releaseSharedStates(); // destroy all objects whose destructor can't be safely called from
                                // ~PhysicsTaskScheduler()

private:
    class WorkersSync;

    void doSimulation();
    void worker();
    void updateActorsPositions();
    bool hasLineOfSight(const Actor* actor1, const Actor* actor2);
    void refreshLOSCache();
    void updateAabbs();
    void updatePtrAabb(const std::shared_ptr<PtrHolder>& ptr);
    void updateStats(Debug::FrameClock::time_point statsEpoch, std::uint32_t frameNumber, Debug::FrameStats& stats);
    std::tuple<std::uint32_t, float> calculateStepConfig(float timeAccum) const;
    void afterPreStep();
    void afterPostStep();
    void afterPostSim();
    void syncWithMainThread();
    void waitForWorkers();
    PhysicsSteps prepareWork(
        float& timeAccum,
        std::vector<Simulation>& simulations,
        Debug::FrameClock::time_point statsEpoch,
        std::uint32_t frameNumber,
        Debug::FrameStats& stats
    );

    std::unique_ptr<WorldFrameData> mWorldFrameData;
    std::vector<Simulation>* mSimulations = nullptr;
    std::unordered_set<const btCollisionObject*> mCollisionObjects;
    float mDefaultPhysicsDt;
    float mPhysicsDt;
    float mTimeAccum = 0.f;
    btCollisionWorld* mCollisionWorld;
    std::vector<LOSRequest> mLOSCache;
    std::set<std::weak_ptr<PtrHolder>, std::owner_less<std::weak_ptr<PtrHolder>>> mUpdateAabb;

    // TODO: use std::experimental::flex_barrier or std::barrier once it becomes a thing
    std::unique_ptr<MWPhysics::Barrier> mPreStepBarrier;
    std::unique_ptr<MWPhysics::Barrier> mPostStepBarrier;
    std::unique_ptr<MWPhysics::Barrier> mPostSimBarrier;

    LockingPolicy mLockingPolicy;
    std::uint32_t mNumThreads;
    std::int32_t mNumJobs = 0;
    std::uint32_t mRemainingSteps = 0;
    std::int32_t mLOSCacheExpiry;
    bool mAdvanceSimulation = false;
    std::atomic<std::int32_t> mNextJob;
    std::atomic<std::int32_t> mNextLOS;
    std::vector<Threads::Thread> mThreads;

    mutable SharedMutex mSimulationMutex{ "physics simulation" };
    mutable SharedMutex mCollisionWorldMutex{ "collision world" };
    mutable SharedMutex mLOSCacheMutex{ "line of sight cache" };
    mutable Mutex mUpdateAabbMutex{ "collision bounds" };

    std::uint32_t mFrameNumber = 0;
    std::atomic<std::uint32_t> mCollisionFrame{ 0 };

    std::uint32_t mPrevStepCount = 1;
    MWPhysics::BudgetMeasurement mBudget;
    MWPhysics::BudgetMeasurement mAsyncBudget;
    std::uint32_t mBudgetCursor = 0;
    Debug::FrameClock::time_point mAsyncStartTime;
    Debug::FrameClock::time_point mTimeBegin;
    Debug::FrameClock::time_point mTimeEnd;
    Debug::FrameClock::time_point mStatsEpoch;

    std::unique_ptr<WorkersSync> mWorkersSync;
};

} // namespace MWPhysics
