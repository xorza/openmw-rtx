#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace Settings {
/// The bytes `text` spells in Base64 (RFC 4648, section 4), or none where it is no such text: where its length is no
/// multiple of four, a character is outside the alphabet, or padding stands before the end.
std::optional<std::string> decodeBase64(std::string_view text);
} // namespace Settings
