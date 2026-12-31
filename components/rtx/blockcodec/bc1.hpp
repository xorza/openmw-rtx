// rgbcx.h, cut to what the game encodes at and reads: BC1 at rgbcx's level 10 and BC3 over it, for ideal decoders, and
// BC1, BC4 and BC5 read. Public Domain or MIT license (you choose - see below), written by Richard Geldreich, Jr.
//
// init() must be called once before a block is encoded, while no other thread encodes. Everything else is thread-safe.
#pragma once
#pragma GCC system_header

#include <algorithm>
#include <cstdint>

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>

namespace rgbcx {
template <typename S>
inline S maximum(S a, S b) {
    return (a > b) ? a : b;
}

template <typename S>
inline S maximum(S a, S b, S c) {
    return maximum(maximum(a, b), c);
}

template <typename S>
inline S maximum(S a, S b, S c, S d) {
    return maximum(maximum(maximum(a, b), c), d);
}

template <typename S>
inline S minimum(S a, S b) {
    return (a < b) ? a : b;
}

template <typename S>
inline S minimum(S a, S b, S c, S d) {
    return minimum(minimum(minimum(a, b), c), d);
}

struct color32 {
    union {
        struct {
            std::uint8_t r;
            std::uint8_t g;
            std::uint8_t b;
            std::uint8_t a;
        };

        std::uint8_t c[4];

        std::uint32_t m;
    };

    void set(std::uint32_t vr, std::uint32_t vg, std::uint32_t vb, std::uint32_t va) {
        c[0] = static_cast<std::uint8_t>(vr);
        c[1] = static_cast<std::uint8_t>(vg);
        c[2] = static_cast<std::uint8_t>(vb);
        c[3] = static_cast<std::uint8_t>(va);
    }
};

void init();

// Encodes a 4x4 block of RGBA pixels to BC1, their alpha ignored, in three colors where allow_3color and they come
// nearer. Black is never drawn as a hole.
void encode_bc1(void* pDst, const std::uint8_t* pPixels, bool allow_3color);

// Encodes a 4x4 block of RGBA pixels to BC3.
void encode_bc3(void* pDst, const std::uint8_t* pPixels);

// Reads a block to 4x4 RGBA pixels: every channel of BC1, red of BC4, red and green of BC5.
void unpack_bc1(const void* pBlock_bits, void* pPixels);
void unpack_bc4(const void* pBlock_bits, std::uint8_t* pPixels);
void unpack_bc5(const void* pBlock_bits, std::uint8_t* pPixels);

enum dxt_constants {
    cDXT1SelectorBits = 2U,
    cDXT1SelectorValues = 1U << cDXT1SelectorBits,
    cDXT1SelectorMask = cDXT1SelectorValues - 1U,
};

struct bc1_block {
    enum { cTotalEndpointBytes = 2, cTotalSelectorBytes = 4 };

    std::uint8_t m_low_color[cTotalEndpointBytes];
    std::uint8_t m_high_color[cTotalEndpointBytes];
    std::uint8_t m_selectors[cTotalSelectorBytes];

    inline std::uint32_t get_low_color() const { return m_low_color[0] | (m_low_color[1] << 8U); }

    inline std::uint32_t get_high_color() const { return m_high_color[0] | (m_high_color[1] << 8U); }

    inline void set_low_color(std::uint16_t c) {
        m_low_color[0] = static_cast<std::uint8_t>(c & 0xFF);
        m_low_color[1] = static_cast<std::uint8_t>((c >> 8) & 0xFF);
    }

    inline void set_high_color(std::uint16_t c) {
        m_high_color[0] = static_cast<std::uint8_t>(c & 0xFF);
        m_high_color[1] = static_cast<std::uint8_t>((c >> 8) & 0xFF);
    }

    inline std::uint32_t get_selector(std::uint32_t x, std::uint32_t y) const {
        assert((x < 4U) && (y < 4U));
        return (m_selectors[y] >> (x * cDXT1SelectorBits)) & cDXT1SelectorMask;
    }

    static inline std::uint16_t pack_unscaled_color(std::uint32_t r, std::uint32_t g, std::uint32_t b) {
        return static_cast<std::uint16_t>(b | (g << 5U) | (r << 11U));
    }
};

struct bc4_block {
    enum { cBC4SelectorBits = 3, cTotalSelectorBytes = 6, cMaxSelectorValues = 8 };

    std::uint8_t m_endpoints[2];

    std::uint8_t m_selectors[cTotalSelectorBytes];

    inline std::uint32_t get_low_alpha() const { return m_endpoints[0]; }

    inline std::uint32_t get_high_alpha() const { return m_endpoints[1]; }

    inline std::uint64_t get_selector_bits() const {
        return ((std::uint64_t)((std::uint32_t)m_selectors[0] | ((std::uint32_t)m_selectors[1] << 8U)
                   | ((std::uint32_t)m_selectors[2] << 16U) | ((std::uint32_t)m_selectors[3] << 24U)))
            | (((std::uint64_t)m_selectors[4]) << 32U) | (((std::uint64_t)m_selectors[5]) << 40U);
    }

    inline std::uint32_t get_selector(std::uint32_t x, std::uint32_t y, std::uint64_t selector_bits) const {
        assert((x < 4U) && (y < 4U));
        return (selector_bits >> (((y * 4) + x) * cBC4SelectorBits)) & (cMaxSelectorValues - 1);
    }

    static inline void get_block_values6(std::uint8_t* pDst, std::uint32_t l, std::uint32_t h) {
        pDst[0] = static_cast<std::uint8_t>(l);
        pDst[1] = static_cast<std::uint8_t>(h);
        pDst[2] = static_cast<std::uint8_t>((l * 4 + h) / 5);
        pDst[3] = static_cast<std::uint8_t>((l * 3 + h * 2) / 5);
        pDst[4] = static_cast<std::uint8_t>((l * 2 + h * 3) / 5);
        pDst[5] = static_cast<std::uint8_t>((l + h * 4) / 5);
        pDst[6] = 0;
        pDst[7] = 255;
    }

    static inline void get_block_values8(std::uint8_t* pDst, std::uint32_t l, std::uint32_t h) {
        pDst[0] = static_cast<std::uint8_t>(l);
        pDst[1] = static_cast<std::uint8_t>(h);
        pDst[2] = static_cast<std::uint8_t>((l * 6 + h) / 7);
        pDst[3] = static_cast<std::uint8_t>((l * 5 + h * 2) / 7);
        pDst[4] = static_cast<std::uint8_t>((l * 4 + h * 3) / 7);
        pDst[5] = static_cast<std::uint8_t>((l * 3 + h * 4) / 7);
        pDst[6] = static_cast<std::uint8_t>((l * 2 + h * 5) / 7);
        pDst[7] = static_cast<std::uint8_t>((l + h * 6) / 7);
    }

    static inline void get_block_values(std::uint8_t* pDst, std::uint32_t l, std::uint32_t h) {
        if (l > h) {
            get_block_values8(pDst, l, h);
        } else {
            get_block_values6(pDst, l, h);
        }
    }
};

} // namespace rgbcx

/*
------------------------------------------------------------------------------
This software is available under 2 licenses -- choose whichever you prefer.
------------------------------------------------------------------------------
ALTERNATIVE A - MIT License
Copyright(c) 2020 Richard Geldreich, Jr.
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files(the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and / or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions :
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
------------------------------------------------------------------------------
ALTERNATIVE B - Public Domain(www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non - commercial, and by any means.
In jurisdictions that recognize copyright laws, the author or authors of this
software dedicate any and all copyright interest in the software to the public
domain.We make this dedication for the benefit of the public at large and to
the detriment of our heirs and successors.We intend this dedication to be an
overt act of relinquishment in perpetuity of all present and future rights to
this software under copyright law.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
------------------------------------------------------------------------------
*/
