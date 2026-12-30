#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "tilearea.hpp"
#include "tileposition.hpp"

namespace Nav {
/// A slot for each tile of an area, in one flat array: a tile's is found by the remainders of its place, so a slot
/// keeps its tile as the area moves, and passes to another once its tile has left.
template <class T>
class TileWindow {
public:
    explicit TileWindow(const TileReach& reach)
        : mSide(2 * reach.getTiles() + 1)
        , mSlots(static_cast<std::size_t>(mSide) * static_cast<std::size_t>(mSide)) {}

    /// The slot of `tile`, which no other tile of one area shares. The caller tells whose it is now.
    T& at(const TilePosition& tile) { return mSlots[getIndex(tile)]; }

    const T& at(const TilePosition& tile) const { return mSlots[getIndex(tile)]; }

    std::span<T> getSlots() { return mSlots; }

    std::span<const T> getSlots() const { return mSlots; }

private:
    std::int32_t mSide;
    std::vector<T> mSlots;

    std::size_t getIndex(const TilePosition& tile) const {
        return getRemainder(tile.x()) * static_cast<std::size_t>(mSide) + getRemainder(tile.y());
    }

    std::size_t getRemainder(const std::int32_t coordinate) const {
        const std::int32_t remainder = coordinate % mSide;
        return static_cast<std::size_t>(remainder < 0 ? remainder + mSide : remainder);
    }
};
} // namespace Nav
