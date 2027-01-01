#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "solidfield.hpp"

namespace Nav {
struct WalkerShape;

/// A field of uninterrupted layers. All floors of a layer have the same area, connect to one another and
/// reach the border after erosion. The heights are still the solid field's, in column order.
class FullLayers {
public:
    /// Borrows the heights and areas of `solid`.
    static std::optional<FullLayers> find(const SolidField& solid, const WalkerShape& walker);

    const FieldShape mShape;

    std::size_t getLayerCount() const { return mAreas.size(); }

    std::uint8_t getArea(const std::size_t layer) const { return mAreas[layer]; }

    std::uint16_t getFloor(const std::int32_t column, const std::int32_t row, const std::size_t layer) const {
        return mFloors
            [(static_cast<std::size_t>(row) * mStride + static_cast<std::size_t>(column)) * getLayerCount() + layer];
    }

private:
    FullLayers(const SolidField& solid, const WalkerShape& walker, std::size_t first, std::size_t layers);

    std::size_t mStride;
    std::span<const std::uint16_t> mFloors;
    std::span<const std::uint8_t> mAreas;
};
} // namespace Nav
