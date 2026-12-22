#pragma once

#include <cstdint>

namespace ESM4
{
    enum MusicType : std::uint32_t
    {
        MusicType_Default = 0,
        MusicType_Public = 1,
        MusicType_Dungeon = 2,
        MusicType_Unknown = 3,
    };
}
