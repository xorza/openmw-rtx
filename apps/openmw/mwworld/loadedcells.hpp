#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace MWWorld {
class CellStore;

/// **Every cell of the world whose references are loaded, and which of them goes next.** A cell joins as it loads, so
/// none is loaded that is not counted here.
class LoadedCells {
public:
    /// How many stand loaded that nobody holds: what was asked of a cell lately is likely asked again. Each is made
    /// again from memory, so a larger number saves little.
    static constexpr std::size_t sSpareMost = 32;

    void add(CellStore& cell) { mCells.push_back(&cell); }

    void clear() { mCells.clear(); }

    std::span<CellStore* const> list() const { return mCells; }

    std::uint64_t stampUse() { return ++mLastUse; }

    /// Takes out the cell nobody holds that was used longest ago, and with it the cells where what it owns stands, or
    /// nothing while few enough are spare. Good until the next call.
    std::span<CellStore* const> takeSpare();

    /// The same of this cell, or nothing where it has to stay.
    std::span<CellStore* const> take(CellStore& cell);

private:
    std::vector<CellStore*> mCells;
    std::vector<CellStore*> mSpare; // by their last use
    std::vector<CellStore*> mTaken;
    std::uint64_t mLastUse = 0;

    static bool hasToStay(const CellStore& cell);

    bool isTaken(const CellStore& cell) const;

    /// Fills `mTaken` from `cell` on, and answers whether all of them may go.
    bool gather(CellStore& cell);
};
} // namespace MWWorld
