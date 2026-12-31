#pragma once

#include <cstdint>
#include <format>
#include <limits>
#include <stdexcept>

namespace Nav {
/// Of two areas that meet in a voxel the greater is walked. Nought is no ground.
enum AreaType : std::uint8_t {
    AreaType_null = 0,
    AreaType_water = 1,
    AreaType_door = 2,
    AreaType_pathgrid = 3,
    AreaType_ground = 63,
};

/// What a unit of the way over an area costs: finite and from nought up, as a search over any other need not end.
class AreaCost {
public:
    /// Throws `std::invalid_argument` for any other, which a script gets as its error.
    // NOLINTNEXTLINE(google-explicit-constructor): a cost is set and scaled as the number it is
    constexpr AreaCost(const float cost)
        : mCost(cost) {
        // Written so that one that is no number is refused as well.
        if (!(cost >= 0 && cost <= std::numeric_limits<float>::max())) {
            throw std::invalid_argument(std::format("An area can't cost {}: a cost is finite and not negative", cost));
        }
    }

    // NOLINTNEXTLINE(google-explicit-constructor): as above
    constexpr operator float() const { return mCost; }

private:
    float mCost;
};

struct AreaCosts {
    AreaCost mWater = 1.0f;
    AreaCost mDoor = 2.0f;
    AreaCost mPathgrid = 1.0f;
    AreaCost mGround = 1.0f;
};
} // namespace Nav
