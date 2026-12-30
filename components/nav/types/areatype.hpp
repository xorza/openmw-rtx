#pragma once

#include <cstdint>

namespace Nav {
/// The first and the last are Recast's own for no ground and for ground.
enum AreaType : std::uint8_t {
    AreaType_null = 0,
    AreaType_water = 1,
    AreaType_door = 2,
    AreaType_pathgrid = 3,
    AreaType_ground = 63,
};

struct AreaCosts {
    float mWater = 1.0f;
    float mDoor = 2.0f;
    float mPathgrid = 1.0f;
    float mGround = 1.0f;
};
} // namespace Nav
