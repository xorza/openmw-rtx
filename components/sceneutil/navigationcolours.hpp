#pragma once

#include <cstdint>

/// What the navigator's overlay paints each thing it shows, the mesh and the paths over it: no two are alike, as they
/// are drawn over one another. Eight bits a channel, red lowest, as Detour's drawing takes them (`colourFromRGBA`).
namespace SceneUtil::NavigationColours {
constexpr std::uint32_t pack(std::uint32_t red, std::uint32_t green, std::uint32_t blue) {
    return red | (green << 8) | (blue << 16) | (0xFFu << 24);
}

constexpr std::uint32_t withAlpha(std::uint32_t colour, std::uint32_t alpha) {
    return (colour & 0x00FFFFFFu) | (alpha << 24);
}

/// What a polygon of the mesh stands on.
inline constexpr std::uint32_t sGround = pack(90, 170, 255);
inline constexpr std::uint32_t sWater = pack(30, 60, 200);
inline constexpr std::uint32_t sDoor = pack(255, 90, 180);

/// An edge a tile shares with the next one, where the two join, and where nothing on the other side meets it.
inline constexpr std::uint32_t sBorderJoined = pack(255, 255, 255);
inline constexpr std::uint32_t sBorderAlone = pack(255, 120, 90);

/// A link of the content's pathgrid, and a path that goes over one.
inline constexpr std::uint32_t sPathgrid = pack(180, 90, 255);

/// A path the mesh gave.
inline constexpr std::uint32_t sPath = pack(60, 230, 60);
/// A path that goes as near to its goal as the mesh gets.
inline constexpr std::uint32_t sPathPart = pack(255, 230, 0);
/// A path from node to node of the pathgrid, as the mesh had none.
inline constexpr std::uint32_t sPathNodes = pack(255, 140, 0);
/// A path straight on by choice.
inline constexpr std::uint32_t sPathStraight = pack(200, 200, 200);
/// No path, or one straight on for want of a mesh.
inline constexpr std::uint32_t sPathMissing = pack(255, 30, 30);
} // namespace SceneUtil::NavigationColours
