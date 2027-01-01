#include "cellreferences.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <unordered_map>
#include <vector>

#include <components/esm/esm3exteriorcellrefid.hpp>

namespace ESM {
std::span<const PlacedReference> CellReferences::of(const RefId& cell) const {
    const auto found = mCells.find(cell);
    if (found == mCells.end()) {
        return {};
    }
    const std::size_t first = mStarts[found->second];
    return std::span(mPlaced).subspan(first, mStarts[found->second + 1] - first);
}

CellRef CellReferences::toCellRef(const PlacedReference& placed) const {
    const ReferenceExtras& extras = extrasOf(placed);
    CellRef reference;
    reference.mRefNum = placed.mNumber;
    reference.mRefID = placed.mName;
    reference.mScale = placed.mScale;
    reference.mOwner = extras.mOwner;
    reference.mGlobalVariable = extras.mGlobalVariable;
    reference.mSoul = extras.mSoul;
    reference.mFaction = extras.mFaction;
    reference.mFactionRank = extras.mFactionRank;
    reference.mChargeInt = extras.mCharge;
    reference.mChargeIntRemainder = 0;
    reference.mEnchantmentCharge = extras.mEnchantmentCharge;
    reference.mCount = extras.mCount;
    reference.mTeleport = extras.mTeleport;
    reference.mDoorDest = extras.mDoorDest;
    reference.mDestCell = extras.mDestCell;
    reference.mLockLevel = extras.mLockLevel;
    reference.mIsLocked = extras.mIsLocked;
    reference.mKey = extras.mKey;
    reference.mTrap = extras.mTrap;
    reference.mReferenceBlocked = extras.mReferenceBlocked;
    reference.mPos = placed.mPosition;
    return reference;
}

std::int32_t CellReferences::count(const RefId& name) const {
    const auto found = mNames.find(name);
    return found == mNames.end() ? 0 : found->second.mCount;
}

std::span<const RefId> CellReferences::cellsHolding(const RefId& name) const {
    const auto found = mNames.find(name);
    if (found == mNames.end()) {
        return {};
    }
    return std::span(mHolding).subspan(found->second.mFirstCell, found->second.mCellCount);
}

void CellReferences::indexNames(const std::span<const RefId> cells) {
    struct Holding {
        Named* mNamed = nullptr;
        std::uint32_t mCell = 0;
    };

    // A name's `mFirstCell` is its last holding until all of them are known.
    std::vector<Holding> holdings;
    std::vector<bool> standing(mExtras.size());
    for (const bool outdoors : { true, false }) {
        for (std::uint32_t cell = 0; cell < cells.size(); ++cell) {
            if (cells[cell].is<ESM3ExteriorCellRefId>() != outdoors) {
                continue;
            }
            for (std::size_t at = mStarts[cell]; at < mStarts[cell + 1]; ++at) {
                const PlacedReference& placed = mPlaced[at];
                if (extrasOf(placed).mIsDeleted) {
                    continue;
                }
                standing[placed.mExtras] = true;
                Named& named = mNames[placed.mName];
                ++named.mCount;
                if (named.mCellCount == 0 || holdings[named.mFirstCell].mCell != cell) {
                    named.mFirstCell = static_cast<std::uint32_t>(holdings.size());
                    ++named.mCellCount;
                    holdings.push_back({ .mNamed = &named, .mCell = cell });
                }
            }
        }
    }

    std::uint32_t start = 0;
    for (auto& [name, named] : mNames) {
        named.mFirstCell = start;
        start += named.mCellCount;
        named.mCellCount = 0;
    }
    mHolding.resize(start);
    for (const Holding& holding : holdings) {
        Named& named = *holding.mNamed;
        mHolding[named.mFirstCell + named.mCellCount++] = cells[holding.mCell];
    }

    for (std::size_t extras = 0; extras < mExtras.size(); ++extras) {
        if (standing[extras] && !mExtras[extras].mKey.empty()) {
            mKeys.push_back(mExtras[extras].mKey);
        }
    }
    std::ranges::sort(mKeys, std::less<>{});
    const auto repeated = std::ranges::unique(mKeys);
    mKeys.erase(repeated.begin(), repeated.end());
}
} // namespace ESM
