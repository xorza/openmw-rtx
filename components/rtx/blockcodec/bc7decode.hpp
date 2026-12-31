// File: bc7decomp.h - Richard Geldreich, Jr. - MIT license or public domain (see end of bc7decomp.cpp)
#pragma once

#include <algorithm>
#include <cstdint>

#include <assert.h>
#include <stdint.h>

namespace bc7decomp {

struct color_rgba {
    std::uint8_t m_comps[4];

    inline const std::uint8_t& operator[](std::uint32_t index) const {
        assert(index < 4);
        return m_comps[index];
    }

    inline std::uint8_t& operator[](std::uint32_t index) {
        assert(index < 4);
        return m_comps[index];
    }
};

// Unpacks a BC7 block to 4x4 RGBA pixels. False, and every pixel nought, where its mode is the reserved one.
bool unpack_bc7(const void* pBlock, color_rgba* pPixels);

} // namespace bc7decomp
