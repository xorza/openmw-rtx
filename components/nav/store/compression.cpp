#include "compression.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include <lz4.h>

#include <components/common/bytes/bytebuffer.hpp>

namespace Nav {
ByteBuffer compress(const std::span<const std::byte> data) {
    const std::size_t originalSize = data.size();
    if (originalSize > LZ4_MAX_INPUT_SIZE) {
        throw std::length_error("Navigation data exceeds the LZ4 block limit");
    }
    const auto inputSize = static_cast<std::int32_t>(originalSize);
    const std::int32_t bound = LZ4_compressBound(inputSize);
    ByteBuffer result(sizeof(originalSize) + static_cast<std::size_t>(bound));
    // LZ4 takes byte buffers through char pointers.
    const std::int32_t size = LZ4_compress_default(
        reinterpret_cast<const char*>(data.data()), reinterpret_cast<char*>(result.data()) + sizeof(originalSize),
        inputSize, bound
    );
    if (size == 0) {
        throw std::runtime_error("Failed to compress");
    }
    std::memcpy(result.data(), &originalSize, sizeof(originalSize));
    result.resize(static_cast<std::size_t>(size) + sizeof(originalSize));
    return result;
}

ByteBuffer decompress(const std::span<const std::byte> data) {
    std::size_t originalSize = 0;
    if (data.size() <= sizeof(originalSize)) {
        throw std::runtime_error("Missing LZ4 block");
    }
    std::memcpy(&originalSize, data.data(), sizeof(originalSize));
    const auto block = data.subspan(sizeof(originalSize));
    // Each length byte can extend an LZ4 match by at most 255 bytes. Bound the allocation before decoding.
    constexpr std::size_t expansionMost = 255;
    if (block.size() > std::numeric_limits<std::int32_t>::max() || originalSize > LZ4_MAX_INPUT_SIZE
        || originalSize > block.size() * expansionMost) {
        throw std::runtime_error("Invalid LZ4 block size");
    }
    ByteBuffer result(originalSize);
    // LZ4 takes byte buffers through char pointers.
    const std::int32_t size = LZ4_decompress_safe(
        reinterpret_cast<const char*>(block.data()), reinterpret_cast<char*>(result.data()),
        static_cast<std::int32_t>(block.size()), static_cast<std::int32_t>(result.size())
    );
    if (size < 0) {
        throw std::runtime_error("Failed to decompress");
    }
    if (std::cmp_not_equal(originalSize, size)) {
        throw std::runtime_error(
            "Size of decompressed data (" + std::to_string(size) + ") doesn't match stored ("
            + std::to_string(originalSize) + ")"
        );
    }
    return result;
}
} // namespace Nav
