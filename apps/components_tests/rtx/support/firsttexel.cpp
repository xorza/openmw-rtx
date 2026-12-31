#include "firsttexel.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <components/pixels/bc1.hpp>
#include <components/pixels/bc7.hpp>
#include <components/pixels/blocktexels.hpp>
#include <components/pixels/colourblock.hpp>

namespace Rtx::Testing {
Texel firstTexelOf(const Pixels::TextureFormat format, const std::span<const std::byte> bytes) {
    Texel texel{};
    if (bytes.size() < std::size_t{ layoutOf(format).mBytes }) {
        ADD_FAILURE() << "a level of " << bytes.size() << " bytes, short of its format's block or texel";
        return texel;
    }
    if (format == Pixels::TextureFormat::Bc7Srgb || format == Pixels::TextureFormat::Bc7Unorm) {
        Pixels::BlockTexels block;
        Pixels::decodeBc7(bytes.first<16>(), block);
        std::memcpy(texel.data(), block.data(), texel.size());
    } else if (Pixels::isBc1(format)) {
        Pixels::BlockTexels block;
        Pixels::decodeBc1(bytes.first<8>(), Pixels::Bc1Palette::ThreeOrFour, block);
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
