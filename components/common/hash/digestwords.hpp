#pragma once

#include <array>
#include <cstdint>
#include <format>
#include <string>

namespace Common {
/// A hundred and twenty-eight bits that name what was hashed: `MurmurHash3_x64_128`'s state as
/// the content keys, the shader tree's digest and the harness hold it, and an image's every bit
/// as `shaders/digest.h` folds them. One name, so a digest handed from one to another is one
/// type.
using DigestWords = std::array<std::uint64_t, 2>;

/// Thirty-two hex digits, the first word first: a stored entry's file, a hashes file and a build's
/// digest all spell one so.
inline std::string spellHash(const DigestWords& words) {
    return std::format("{:016x}{:016x}", words[0], words[1]);
}
} // namespace Common

using Common::DigestWords;
