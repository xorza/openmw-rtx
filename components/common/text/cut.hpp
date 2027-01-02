#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Common {
/// The longest start of `text` of at most `most` bytes that ends on a whole UTF-8 character: a cut inside one, made
/// here or before `text` was handed over, leaves a half that reads as none.
constexpr std::string_view cutText(std::string_view text, const std::size_t most) {
    text = text.substr(0, most);
    for (std::size_t back = 1; back <= std::min<std::size_t>(4, text.size()); ++back) {
        const auto byte = static_cast<std::uint8_t>(text[text.size() - back]);
        if ((byte & 0xC0) == 0x80) {
            continue;
        }
        const std::size_t needs = byte >= 0xF0 ? 4 : byte >= 0xE0 ? 3 : byte >= 0xC0 ? 2 : 1;
        return needs > back ? text.substr(0, text.size() - back) : text;
    }
    return text;
}
} // namespace Common
