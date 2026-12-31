#pragma once

#include <cstdint>

#include <glm/vec4.hpp>

#include <components/common/containers/runs.hpp>
#include <components/rtx/base/index.hpp>
#include <components/rtx/scene/material.hpp>

namespace Rtx::Testing {
/// One terrain layer over a mask the scene already holds: `wholeLayer` with its texture, its
/// mask and its grid filled in, and the identity transforms unless a tiling is named. A
/// helper rather than a designated initialiser, because the row is the device's and a
/// value-initialised transform places the texture at one texel.
inline MaterialLayer layerOf(
    const TextureIndex diffuse,
    const Run mask = {},
    const std::uint32_t maskWidth = 0,
    const std::uint32_t maskHeight = 0,
    const glm::vec4& diffuseTransform = glm::vec4(1.0f, 1.0f, 0.0f, 0.0f)
) {
    MaterialLayer layer = wholeLayer();
    layer.mDiffuse = diffuse.at();
    layer.mMaskOffset = mask.mOffset;
    layer.mMaskWidth = maskWidth;
    layer.mMaskHeight = maskHeight;
    layer.mDiffuseTransform = diffuseTransform;
    return layer;
}
} // namespace Rtx::Testing
