#include "base64.hpp"

#include <array>
#include <cstdint>

namespace Settings {
namespace {
constexpr std::uint8_t sNoDigit = 64;

/// The six bits each character stands for.
constexpr std::array<std::uint8_t, 256> sDigits = [] {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static_assert(alphabet.size() == sNoDigit);
    std::array<std::uint8_t, 256> digits{};
    digits.fill(sNoDigit);
    for (std::uint8_t digit = 0; digit < sNoDigit; ++digit) {
        digits[static_cast<std::uint8_t>(alphabet[digit])] = digit;
    }
    return digits;
}();
} // namespace

std::optional<std::string> decodeBase64(std::string_view text) {
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }
    std::string bytes;
    bytes.reserve(text.size() / 4 * 3);
    // One group of four is padded, the last, and by two characters at the most. Padding is no digit, so any more of it
    // is refused below.
    for (std::int32_t padding = 0; padding < 2 && text.ends_with('='); ++padding) {
        text.remove_suffix(1);
    }
    std::uint32_t bits = 0;
    std::uint32_t held = 0;
    for (const char character : text) {
        const std::uint8_t digit = sDigits[static_cast<std::uint8_t>(character)];
        if (digit == sNoDigit) {
            return std::nullopt;
        }
        bits = (bits << 6) | digit;
        held += 6;
        if (held >= 8) {
            held -= 8;
            bytes += static_cast<char>((bits >> held) & 0xff);
        }
    }
    return bytes;
}
} // namespace Settings
