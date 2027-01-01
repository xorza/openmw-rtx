#pragma once

#include <cstddef>
#include <span>

#include <components/common/bytes/bytebuffer.hpp>

namespace Nav {
[[nodiscard]] ByteBuffer compress(std::span<const std::byte> data);

[[nodiscard]] ByteBuffer decompress(std::span<const std::byte> data);
} // namespace Nav
