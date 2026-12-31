#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace TestingOpenMW {
/// `bytes` spelled in Base64 (RFC 4648, section 4), as the packed defaults a game is installed with are.
inline std::string encodeBase64(const std::string_view bytes) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const std::string_view group = bytes.substr(at, 3);
        std::uint32_t bits = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            bits = (bits << 8) | (i < group.size() ? static_cast<std::uint8_t>(group[i]) : 0u);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            text += i <= group.size() ? alphabet[(bits >> (18 - 6 * i)) & 63] : '=';
        }
    }
    return text;
}
} // namespace TestingOpenMW
