#pragma once

#include <utility>

namespace MWWorld {
class CellStore;
class ConstPtr;

/// Keeps a cell's references loaded while it lives.
class CellHold {
public:
    CellHold() = default;
    explicit CellHold(const CellStore& cell);

    /// Of the cell an object stands in, or what carries it does. Nothing where that is none.
    explicit CellHold(const ConstPtr& object);

    CellHold(CellHold&& other) noexcept
        : mCell(std::exchange(other.mCell, nullptr)) {}

    CellHold& operator=(CellHold&& other) noexcept {
        std::swap(mCell, other.mCell);
        return *this;
    }

    CellHold(const CellHold&) = delete;
    CellHold& operator=(const CellHold&) = delete;
    ~CellHold();

private:
    const CellStore* mCell = nullptr;

    void take(const CellStore& cell);
};
} // namespace MWWorld
