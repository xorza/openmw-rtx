#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

#include <components/common/language/namedenum.hpp>
#include <components/pixels/textureformat.hpp>

namespace Rtx {
/// What a texture's texels are: a colour, which the file holds display-encoded and the hardware decodes inside the
/// filter; data, which is read as it is stored; or a normal map, whose channels are a direction that the sRGB
/// curve would bend toward one corner. The file does not say which it is; what a surface binds it as does, so the
/// texture table keys a slot on it as it keys one on the wrap.
///
/// **A normal map is an encoding of its own because of what is made beside it**, and not because of how it is
/// stored: its companion is the roughness each of its levels loses to the normals it averages
/// (`TextureCompanion::Spread`), where every other's is neutral.
enum class TextureEncoding : std::uint8_t {
    Colour = 0,
    Data = 1,
    Normal = 2,

    /// A classic pair's base colour and its metal-roughness map, each made on the host of the
    /// pair's diffuse and its classic `_spec` together (`ConversionPass`), so a slot of one is keyed
    /// by both files.
    ConvertedColour = 3,
    ConvertedSpecular = 4,
};

inline constexpr std::size_t sTextureEncodingCount = static_cast<std::size_t>(TextureEncoding::ConvertedSpecular) + 1;

/// What a crash report names an encoding by (`ContentPreprocessor::chain`).
inline constexpr NamedEnum sTextureEncodings{ std::array{
    std::pair{ TextureEncoding::Colour, std::string_view("colour") },
    std::pair{ TextureEncoding::Data, std::string_view("data") },
    std::pair{ TextureEncoding::Normal, std::string_view("normal") },
    std::pair{ TextureEncoding::ConvertedColour, std::string_view("converted colour") },
    std::pair{ TextureEncoding::ConvertedSpecular, std::string_view("converted specular") },
} };
static_assert(sTextureEncodings.mNames.size() == sTextureEncodingCount);

/// Whether `encoding`'s texels are display-encoded: a colour, converted or as it stands.
inline constexpr bool isColour(const TextureEncoding encoding) {
    return encoding == TextureEncoding::Colour || encoding == TextureEncoding::ConvertedColour;
}

/// How the bytes of a texture read as `encoding` stand for light.
inline constexpr Pixels::Transfer transferOf(const TextureEncoding encoding) {
    return isColour(encoding) ? Pixels::Transfer::Srgb : Pixels::Transfer::Linear;
}

/// Whether a slot of `encoding` is made of two files: a classic pair's.
inline constexpr bool isConverted(const TextureEncoding encoding) {
    return encoding == TextureEncoding::ConvertedColour || encoding == TextureEncoding::ConvertedSpecular;
}

/// What stands beside a texture at its slot of the companion array.
enum class TextureCompanion : std::uint8_t {
    /// Nothing measured.
    Neutral,

    /// The roughness a normal map's levels lose to the normals they average, measured on the
    /// device.
    Spread,
};
} // namespace Rtx
