#include "loadedcells.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <span>
#include <vector>

#include "cellstore.hpp"

namespace MWWorld {
std::span<CellStore* const> LoadedCells::takeSpare() {
    if (mCells.size() <= sSpareMost) {
        return {};
    }
    mSpare.clear();
    for (CellStore* const cell : mCells) {
        if (!hasToStay(*cell)) {
            mSpare.push_back(cell);
        }
    }
    if (mSpare.size() <= sSpareMost) {
        return {};
    }
    std::ranges::sort(mSpare, std::less<>{}, &CellStore::mLastUse);
    for (CellStore* const cell : mSpare) {
        if (const std::span<CellStore* const> taken = take(*cell); !taken.empty()) {
            return taken;
        }
    }
    return {};
}

std::span<CellStore* const> LoadedCells::take(CellStore& cell) {
    if (!gather(cell)) {
        return {};
    }
    std::erase_if(mCells, [&](const CellStore* const one) { return isTaken(*one); });
    return mTaken;
}

bool LoadedCells::hasToStay(const CellStore& cell) {
    // A saved game has no form for the references of an ESM4 cell.
    return cell.mHolds > 0 || cell.getCell()->isEsm4();
}

bool LoadedCells::isTaken(const CellStore& cell) const {
    return std::ranges::find(mTaken, &cell) != mTaken.end();
}

bool LoadedCells::gather(CellStore& cell) {
    mTaken.assign(1, &cell);
    // Bounded by the loaded cells, each of which is taken once.
    for (std::size_t at = 0; at < mTaken.size(); ++at) {
        if (hasToStay(*mTaken[at])) {
            return false;
        }
        for (const auto& [object, standsIn] : mTaken[at]->mLoaded->mMovedToAnotherCell) {
            if (standsIn->isLoaded() && !isTaken(*standsIn)) {
                mTaken.push_back(standsIn);
            }
        }
    }
    return true;
}
} // namespace MWWorld
