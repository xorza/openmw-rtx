#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/refnum.hpp>

namespace ESM {
/// A reference as the content leaves it, in what all of them have: a content holds millions.
struct PlacedReference {
    RefId mName;
    RefNum mNumber;
    Position mPosition;
    float mScale = 1;
    std::uint32_t mExtras = 0; // which of the table's `ReferenceExtras` it has, the first of them none
};

/// What few references have, held once for all that have the same. Its defaults are those of `CellRef::blank`.
struct ReferenceExtras {
    bool mIsDeleted = false;
    bool mIsLocked = false;
    bool mTeleport = false;
    std::int8_t mReferenceBlocked = -1;
    std::int32_t mFactionRank = -2;
    std::int32_t mCharge = -1; // the bits of either charge
    float mEnchantmentCharge = -1;
    std::int32_t mCount = 1;
    std::int32_t mLockLevel = 0;
    RefId mOwner;
    RefId mGlobalVariable;
    RefId mSoul;
    RefId mFaction;
    RefId mKey;
    RefId mTrap;
    Position mDoorDest;
    std::string mDestCell;

    ReferenceExtras() = default;
    ReferenceExtras(const CellRef& reference, bool isDeleted);

    friend bool operator==(const ReferenceExtras&, const ReferenceExtras&) = default;
};

struct ReferenceExtrasHash {
    std::size_t operator()(const ReferenceExtras& extras) const;
};
} // namespace ESM
