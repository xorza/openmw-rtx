#pragma once

#include <cstdint>

#include "areatype.hpp"

namespace Nav {
using Flags = std::uint16_t;

enum Flag : Flags {
    Flag_none = 0,
    Flag_walk = 1 << 0,
    Flag_swim = 1 << 1,
    Flag_openDoor = 1 << 2,
    Flag_usePathgrid = 1 << 3,
};

/// What a walker is to be able to do to walk on `area`. Nothing opens one that is no ground.
constexpr Flags getFlags(const AreaType area) {
    switch (area) {
        case AreaType_water:
            return Flag_swim;
        case AreaType_door:
            return Flag_openDoor;
        case AreaType_pathgrid:
            return Flag_usePathgrid;
        case AreaType_ground:
            return Flag_walk;
        case AreaType_null:
            break;
    }
    return Flag_none;
}
} // namespace Nav
