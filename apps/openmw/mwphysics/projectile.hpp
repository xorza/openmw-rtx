#pragma once

#include <atomic>
#include <memory>

#include <LinearMath/btVector3.h>

#include <components/common/locking/mutex.hpp>

#include "ptrholder.hpp"

class btCollisionObject;
class btCollisionShape;
class btConvexShape;

namespace osg {
class Vec3f;
}

namespace MWPhysics {
class PhysicsTaskScheduler;
class PhysicsSystem;

class Projectile final : public PtrHolder {
public:
    Projectile(const Projectile&) = delete;
    Projectile& operator=(const Projectile&) = delete;
    Projectile(
        const MWWorld::Ptr& caster,
        const osg::Vec3f& position,
        float radius,
        PhysicsTaskScheduler* scheduler,
        PhysicsSystem* physicssystem
    );
    ~Projectile() override;

    btConvexShape* getConvexShape() const { return mConvexShape; }

    void updateCollisionObjectPosition();

    bool isActive() const { return mActive.load(std::memory_order_acquire); }

    MWWorld::Ptr getTarget() const;

    MWWorld::Ptr getCaster() const;
    void setCaster(const MWWorld::Ptr& caster);

    const btCollisionObject* getCasterCollisionObject() const { return mCasterColObj; }

    void setHitWater() { mHitWater = true; }

    bool getHitWater() const { return mHitWater; }

    void hit(const btCollisionObject* target, btVector3 pos, btVector3 normal);

    void setValidTargets(const std::vector<MWWorld::Ptr>& targets);
    bool isValidTarget(const btCollisionObject* target) const;

    btVector3 getHitPosition() const { return mHitPosition; }

    btVector3 getHitNormal() const { return mHitNormal; }

private:
    std::unique_ptr<btCollisionShape> mShape;
    btConvexShape* mConvexShape;

    bool mHitWater = false;
    std::atomic<bool> mActive;
    MWWorld::Ptr mCaster;
    const btCollisionObject* mCasterColObj{};
    const btCollisionObject* mHitTarget = nullptr;
    btVector3 mHitPosition;
    btVector3 mHitNormal;

    std::vector<const btCollisionObject*> mValidTargets;

    mutable Mutex mMutex{ "projectile" };

    PhysicsSystem* mPhysics;
    PhysicsTaskScheduler* mTaskScheduler;
};

} // namespace MWPhysics
