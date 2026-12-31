#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>

namespace Nav {
/// What a search may go over, and what each unit of it costs.
class SearchFilter {
public:
    explicit SearchFilter(const Flags include, const AreaCosts& costs = {})
        : mInclude(include) {
        mCosts.fill(1);
        mCosts[AreaType_water] = costs.mWater;
        mCosts[AreaType_door] = costs.mDoor;
        mCosts[AreaType_pathgrid] = costs.mPathgrid;
        mCosts[AreaType_ground] = costs.mGround;
    }

    Flags getInclude() const { return mInclude; }

    bool isOpen(const Flags flags) const { return (flags & mInclude) != 0; }

    float getCost(const std::uint8_t area) const { return mCosts[area]; }

private:
    std::array<float, std::size_t{ AreaType_ground } + 1> mCosts{};
    Flags mInclude;
};
} // namespace Nav
