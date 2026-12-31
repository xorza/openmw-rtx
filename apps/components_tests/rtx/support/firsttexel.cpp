#include "firsttexel.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <components/rtx/blockcodec/bc1.hpp>
#include <components/rtx/blockcodec/bc7.hpp>
#include <components/rtx/blockcodec/blocktexels.hpp>
#include <components/rtx/blockcodec/colourblock.hpp>

namespace Rtx::Testing {
Texel firstTexelOf(const TextureFormat format, const std::span<const std::byte> bytes) {
    Texel texel{};
    if (bytes.size() < std::size_t{ layoutOf(format).mBytes }) {
        ADD_FAILURE() << "a level of " << bytes.size() << " bytes, short of its format's block or texel";
        return texel;
    }
    if (format == TextureFormat::Bc7Srgb || format == TextureFormat::Bc7Unorm) {
        BlockTexels block;
        decodeBc7(bytes.first<16>(), block);
        std::memcpy(texel.data(), block.data(), texel.size());
    } else if (isBc1(format)) {
        BlockTexels block;
        decodeBc1(bytes.first<8>(), Bc1Palette::ThreeOrFour, block);
        std::memcpy(texel.data(), block.data(), texel.size());
    } else {
        std::memcpy(texel.data(), bytes.data(), texel.size());
    }
    return texel;
}

::testing::AssertionResult isNear(const Texel& got, const Texel& want, const std::int32_t step) {
    for (std::size_t channel = 0; channel < got.size(); ++channel) {
        if (std::abs(static_cast<std::int32_t>(got[channel]) - static_cast<std::int32_t>(want[channel])) > step) {
            return ::testing::AssertionFailure()
                << "channel " << channel << " is " << static_cast<std::int32_t>(got[channel]) << " where "
                << static_cast<std::int32_t>(want[channel]) << " was asked, within " << step << " ("
                << static_cast<std::int32_t>(got[0]) << ", " << static_cast<std::int32_t>(got[1]) << ", "
                << static_cast<std::int32_t>(got[2]) << ", " << static_cast<std::int32_t>(got[3]) << ")";
        }
    }
    return ::testing::AssertionSuccess();
}
} // namespace Rtx::Testing
