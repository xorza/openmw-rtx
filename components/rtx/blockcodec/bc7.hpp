// File: bc7enc.h - Richard Geldreich, Jr. - MIT license or public domain (see end of bc7enc.cpp)
#pragma once

#include <cstdint>

#include <stdint.h>

// bc7enc_compress_block_init() MUST be called before calling bc7enc_compress_block().
void bc7enc_compress_block_init();

// Packs a block of 4x4 RGBA pixels, R first in memory, to a BC7 block of 16 bytes: an opaque one in mode 1 or 6 and one
// with an alpha in 5, 6 or 7, of the modes mode_mask has a bit for. It must have one the block can take. The error is
// weighed in luma and chroma where perceptual, else a channel each.
void bc7enc_compress_block(void* pBlock, const void* pPixelsRGBA, std::uint32_t mode_mask, bool perceptual);
