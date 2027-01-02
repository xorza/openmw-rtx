#include "contacttestwrapper.h"

#include <mutex>

#include <components/common/locking/mutex.hpp>

namespace MWPhysics {
namespace {
// Concurrent calls to contactPairTest (and by extension contactTest) are forbidden.
Mutex contactMutex{ "physics contact test" };
} // namespace

void ContactTestWrapper::contactTest(
    btCollisionWorld* collisionWorld,
    btCollisionObject* colObj,
    btCollisionWorld::ContactResultCallback& resultCallback
) {
    std::unique_lock lock(contactMutex);
    collisionWorld->contactTest(colObj, resultCallback);
}

void ContactTestWrapper::contactPairTest(
    btCollisionWorld* collisionWorld,
    btCollisionObject* colObjA,
    btCollisionObject* colObjB,
    btCollisionWorld::ContactResultCallback& resultCallback
) {
    std::unique_lock lock(contactMutex);
    collisionWorld->contactPairTest(colObjA, colObjB, resultCallback);
}

} // namespace MWPhysics
