#include "placedreference.hpp"

#include <cstddef>

#include <components/common/hash/hashcombine.hpp>

namespace ESM {
ReferenceExtras::ReferenceExtras(const CellRef& reference, const bool isDeleted)
    : mIsDeleted(isDeleted)
    , mIsLocked(reference.mIsLocked)
    , mTeleport(reference.mTeleport)
    , mReferenceBlocked(reference.mReferenceBlocked)
    , mFactionRank(reference.mFactionRank)
    , mCharge(reference.mChargeInt)
    , mEnchantmentCharge(reference.mEnchantmentCharge)
    , mCount(reference.mCount)
    , mLockLevel(reference.mLockLevel)
    , mOwner(reference.mOwner)
    , mGlobalVariable(reference.mGlobalVariable)
    , mSoul(reference.mSoul)
    , mFaction(reference.mFaction)
    , mKey(reference.mKey)
    , mTrap(reference.mTrap)
    , mDoorDest(reference.mDoorDest)
    , mDestCell(reference.mDestCell) {}

std::size_t ReferenceExtrasHash::operator()(const ReferenceExtras& extras) const {
    std::size_t seed = 0;
    Common::hashCombine(seed, extras.mIsDeleted);
    Common::hashCombine(seed, extras.mIsLocked);
    Common::hashCombine(seed, extras.mTeleport);
    Common::hashCombine(seed, extras.mReferenceBlocked);
    Common::hashCombine(seed, extras.mFactionRank);
    Common::hashCombine(seed, extras.mCharge);
    Common::hashCombine(seed, extras.mEnchantmentCharge);
    Common::hashCombine(seed, extras.mCount);
    Common::hashCombine(seed, extras.mLockLevel);
    Common::hashCombine(seed, extras.mOwner);
    Common::hashCombine(seed, extras.mGlobalVariable);
    Common::hashCombine(seed, extras.mSoul);
    Common::hashCombine(seed, extras.mFaction);
    Common::hashCombine(seed, extras.mKey);
    Common::hashCombine(seed, extras.mTrap);
    for (std::size_t axis = 0; axis < 3; ++axis) {
        Common::hashCombine(seed, extras.mDoorDest.pos[axis]);
        Common::hashCombine(seed, extras.mDoorDest.rot[axis]);
    }
    Common::hashCombine(seed, extras.mDestCell);
    return seed;
}
} // namespace ESM
