#pragma once

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

#include <components/common/language/namedenum.hpp>

namespace Sky {
/// Which of the two moons over Vvardenfell.
enum class Moon {
    Masser,
    Secunda,

    Count,
};

/// Each moon by the name the configuration spells its keys with, `Moons_<name>_Size`.
inline constexpr NamedEnum sMoonNames{ std::array{
    std::pair{ Moon::Masser, std::string_view("Masser") },
    std::pair{ Moon::Secunda, std::string_view("Secunda") },
} };

constexpr std::size_t indexOf(Moon moon) {
    return static_cast<std::size_t>(moon);
}

inline constexpr std::size_t sMoonCount = indexOf(Moon::Count);
} // namespace Sky
