#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "digestwords.hpp"

namespace Common {
/// The word at `at`, whatever its alignment.
inline std::uint64_t loadWord(const std::byte* const at) {
    std::uint64_t word = 0;
    std::memcpy(&word, at, sizeof(word));
    return word;
}

/// `MurmurHash3_x64_128`, Austin Appleby's, which is in the public domain, with all 128 bits of its state for a seed.
/// In a header alone, as the SPIR-V tools hash and link nothing of the components.
inline DigestWords murmurHash3(const std::span<const std::byte> bytes, const DigestWords& seed) {
    constexpr std::uint64_t first = 0x87c37b91114253d5;
    constexpr std::uint64_t second = 0x4cf5ad432745937f;
    const auto mixLow = [](const std::uint64_t word) { return std::rotl(word * first, 31) * second; };
    const auto mixHigh = [](const std::uint64_t word) { return std::rotl(word * second, 33) * first; };
    const auto finish = [](std::uint64_t word) {
        word = (word ^ (word >> 33)) * 0xff51afd7ed558ccd;
        word = (word ^ (word >> 33)) * 0xc4ceb9fe1a85ec53;
        return word ^ (word >> 33);
    };

    std::uint64_t low = seed[0];
    std::uint64_t high = seed[1];
    constexpr std::size_t block = 2 * sizeof(std::uint64_t);
    const std::size_t whole = bytes.size() / block * block;
    for (std::size_t at = 0; at < whole; at += block) {
        low ^= mixLow(loadWord(bytes.data() + at));
        low = (std::rotl(low, 27) + high) * 5 + 0x52dce729;
        high ^= mixHigh(loadWord(bytes.data() + at + sizeof(std::uint64_t)));
        high = (std::rotl(high, 31) + low) * 5 + 0x38495ab5;
    }

    // What is left is a block whose other bytes are nought, which its two words mix to nought.
    if (whole != bytes.size()) {
        std::byte rest[block]{};
        std::memcpy(rest, bytes.data() + whole, bytes.size() - whole);
        high ^= mixHigh(loadWord(rest + sizeof(std::uint64_t)));
        low ^= mixLow(loadWord(rest));
    }

    low ^= bytes.size();
    high ^= bytes.size();
    low += high;
    high += low;
    low = finish(low);
    high = finish(high);
    low += high;
    high += low;
    return { low, high };
}
} // namespace Common
