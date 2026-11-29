#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace Rtx::Testing
{
    /// A BC7 block written a field at a time, each field's least significant bit first and the fields in the order the
    /// format lays them, from the block's first bit: what a test states a block by, so each field it reads is named.
    class Bc7Writer
    {
    public:
        Bc7Writer& put(std::uint32_t value, std::uint32_t bits)
        {
            assert(bits <= 32 && mAt + bits <= 128 && "a field past the block");
            assert((bits == 32 || value < (1u << bits)) && "a value wider than its field");
            for (std::uint32_t bit = 0; bit < bits; ++bit, ++mAt)
                if ((value >> bit) & 1u)
                    mBytes[mAt / 8] |= static_cast<std::byte>(1u << (mAt % 8));
            return *this;
        }

        std::array<std::byte, 16> block() const
        {
            assert(mAt == 128 && "a block short of its 128 bits");
            return mBytes;
        }

    private:
        std::array<std::byte, 16> mBytes{};
        std::uint32_t mAt = 0;
    };

    /// A mode 6 block: one subset of RGBA endpoints, seven bits a channel with a p-bit each that is their eighth and
    /// lowest, and a four-bit index a texel, the first texel's top bit implied nought.
    inline std::array<std::byte, 16> bc7Mode6(const std::array<std::uint32_t, 4>& first,
        const std::array<std::uint32_t, 4>& second, std::uint32_t firstBit, std::uint32_t secondBit,
        const std::array<std::uint32_t, 16>& indices)
    {
        Bc7Writer writer;
        writer.put(1u << 6, 7);
        for (std::size_t channel = 0; channel < 4; ++channel)
            writer.put(first[channel], 7).put(second[channel], 7);
        writer.put(firstBit, 1).put(secondBit, 1);
        for (std::size_t texel = 0; texel < 16; ++texel)
            writer.put(indices[texel], texel == 0 ? 3 : 4);
        return writer.block();
    }

    /// A mode 5 block: one subset, its colour endpoints seven bits a channel and its alpha's eight, each with indices
    /// of two bits of its own, the first texel's top bit implied nought, and `rotation` the channel the alpha trades
    /// places with once both are interpolated (1 red, 2 green, 3 blue).
    inline std::array<std::byte, 16> bc7Mode5(std::uint32_t rotation, const std::array<std::uint32_t, 3>& firstColour,
        const std::array<std::uint32_t, 3>& secondColour, std::uint32_t firstAlpha, std::uint32_t secondAlpha,
        const std::array<std::uint32_t, 16>& colourIndices, const std::array<std::uint32_t, 16>& alphaIndices)
    {
        Bc7Writer writer;
        writer.put(1u << 5, 6).put(rotation, 2);
        for (std::size_t channel = 0; channel < 3; ++channel)
            writer.put(firstColour[channel], 7).put(secondColour[channel], 7);
        writer.put(firstAlpha, 8).put(secondAlpha, 8);
        for (std::size_t texel = 0; texel < 16; ++texel)
            writer.put(colourIndices[texel], texel == 0 ? 1 : 2);
        for (std::size_t texel = 0; texel < 16; ++texel)
            writer.put(alphaIndices[texel], texel == 0 ? 1 : 2);
        return writer.block();
    }

    /// The mode 6 block the image tests share and the texels it decodes to, by BC7's rule that an index's weight `w`
    /// of 64 mixes its endpoints as `((64 - w) e0 + w e1 + 32) >> 6`. Its endpoints, seven bits and a p-bit:
    /// red 16 and 120, green 100 and 4, blue 0 and 127, alpha 127 and 0, the p-bits 0 and 1, so `e0 = (32, 200, 0,
    /// 254)` and `e1 = (241, 9, 255, 1)`. Index 0 in every texel but the sixth, 8 (a weight of 34), and the last,
    /// 15 (64): the sixth is `(30 × 32 + 34 × 241 + 32) >> 6 = 9186 >> 6 = 143`, `(30 × 200 + 34 × 9 + 32) >> 6 =
    /// 6338 >> 6 = 99`, `(34 × 255 + 32) >> 6 = 8702 >> 6 = 135` and `(30 × 254 + 34 + 32) >> 6 = 7686 >> 6 = 120`.
    /// No texel is opaque: the alpha runs from 254 down to 1.
    inline std::array<std::byte, 16> sharedBc7Block()
    {
        std::array<std::uint32_t, 16> indices{};
        indices[5] = 8;
        indices[15] = 15;
        return bc7Mode6({ 16, 100, 0, 127 }, { 120, 4, 127, 0 }, 0, 1, indices);
    }

    /// What `sharedBc7Block` decodes to, RGBA8 a texel along rows from the top left.
    inline std::array<std::uint8_t, 64> sharedBc7Texels()
    {
        std::array<std::uint8_t, 64> texels{};
        for (std::size_t texel = 0; texel < 16; ++texel)
        {
            const std::array<std::uint8_t, 4> rgba = texel == 5 ? std::array<std::uint8_t, 4>{ 143, 99, 135, 120 }
                : texel == 15                                   ? std::array<std::uint8_t, 4>{ 241, 9, 255, 1 }
                                                                : std::array<std::uint8_t, 4>{ 32, 200, 0, 254 };
            for (std::size_t channel = 0; channel < 4; ++channel)
                texels[texel * 4 + channel] = rgba[channel];
        }
        return texels;
    }
}
