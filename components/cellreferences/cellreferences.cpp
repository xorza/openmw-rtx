#include "cellreferences.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numeric>
#include <span>
#include <unordered_map>
#include <utility>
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

const RefId* CellReferences::cellOf(const RefNum& number) const {
    const auto numberAt = [this](const std::uint32_t at) { return mPlaced[at].mNumber; };
    const auto found = std::ranges::lower_bound(mByNumber, number, std::less<>{}, numberAt);
    if (found == mByNumber.end() || numberAt(*found) != number) {
        return nullptr;
    }
    const auto after = std::ranges::upper_bound(mStarts, std::size_t{ *found });
    return &mNamesOfCells[static_cast<std::size_t>(after - mStarts.begin()) - 1];
}

// A radix sort, as a comparison reaches into the table at random: millions of references are sorted at every start.
void CellReferences::indexNumbers() {
    constexpr std::uint32_t digitBits = 12;
    constexpr std::uint32_t digitCount = 1u << digitBits;

    mByNumber.resize(mPlaced.size());
    std::iota(mByNumber.begin(), mByNumber.end(), 0u);
    std::vector<std::uint32_t> sorted(mByNumber.size());
    const auto sortBy = [&](const auto& digitOf) {
        std::array<std::uint32_t, digitCount + 1> starts{};
        for (const PlacedReference& placed : mPlaced) {
            ++starts[digitOf(placed.mNumber) + 1];
        }
        std::partial_sum(starts.begin(), starts.end(), starts.begin());
        for (const std::uint32_t at : mByNumber) {
            sorted[starts[digitOf(mPlaced[at].mNumber)]++] = at;
        }
        mByNumber.swap(sorted);
    };

    // The file first, as a number is ordered by its index and then by its file.
    for (std::uint32_t shift = 0; shift < 32; shift += digitBits) {
        sortBy([shift](const RefNum& number) {
            return static_cast<std::uint32_t>(number.mContentFile) >> shift & (digitCount - 1);
        });
    }
    for (std::uint32_t shift = 0; shift < 32; shift += digitBits) {
        sortBy([shift](const RefNum& number) { return number.mIndex >> shift & (digitCount - 1); });
    }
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
