#pragma once

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <span>

#include <components/rtx/renderer/guirenderer.hpp>
#include <components/rtx/scene/slot.hpp>

namespace Rtx::Testing {
/// A rectangle of a texture, four bytes a pixel, tightly packed, row zero first: `lend` and
/// `send` with a copy in front of them, for a test that already holds the pixels.
inline void writeTexture(
    GuiRenderer& renderer,
    const GuiSlot slot,
    const GuiRegion& region,
    const std::span<const std::uint8_t> rgba
) {
    const std::span<std::uint8_t> into = renderer.lendGuiTexture(slot, region);
    assert(rgba.size() == into.size() && "the region's own rows");

    std::memcpy(into.data(), rgba.data(), into.size());
    renderer.sendGuiTexture(slot);
}

/// A packed vertex colour, in the order MyGUI writes one: red in the low byte.
constexpr std::uint32_t packColour(std::uint8_t red, std::uint8_t green, std::uint8_t blue, std::uint8_t alpha) {
    return static_cast<std::uint32_t>(red) | (static_cast<std::uint32_t>(green) << 8)
        | (static_cast<std::uint32_t>(blue) << 16) | (static_cast<std::uint32_t>(alpha) << 24);
}

/// Two triangles of a rectangle in clip space, with texture coordinates over the whole of it.
///
/// Given MyGUI's orientation rather than Vulkan's: `top` is the coordinate nearer +1, because
/// MyGUI computes its vertices for a clip space with +Y up.
///
/// **Shared by the pass's own test and the renderer's.** Named for the interface rather than the
/// shape, because `mirror/walk/extractor/fixture.hpp` already has a `makeQuad` and it builds an `osg::Geometry`.
inline std::array<GuiVertex, 6> makeGuiQuad(float left, float top, float right, float bottom, std::uint32_t colour) {
    const GuiVertex topLeft{ .mX = left, .mY = top, .mZ = 0.0f, .mColour = colour, .mU = 0.0f, .mV = 0.0f };
    const GuiVertex topRight{ .mX = right, .mY = top, .mZ = 0.0f, .mColour = colour, .mU = 1.0f, .mV = 0.0f };
    const GuiVertex bottomLeft{ .mX = left, .mY = bottom, .mZ = 0.0f, .mColour = colour, .mU = 0.0f, .mV = 1.0f };
    const GuiVertex bottomRight{ .mX = right, .mY = bottom, .mZ = 0.0f, .mColour = colour, .mU = 1.0f, .mV = 1.0f };

    return { topLeft, bottomLeft, bottomRight, topLeft, bottomRight, topRight };
}
} // namespace Rtx::Testing
