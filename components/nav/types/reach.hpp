#pragma once

#include <cstdint>

namespace Nav {
/// What a path is good for: to its goal alone, or as near to it as there is a way.
enum class Reach : std::uint8_t {
    Goal,
    Nearest,
};
} // namespace Nav
