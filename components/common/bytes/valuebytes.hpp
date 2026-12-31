#pragma once

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace Common {
// **A stored value is its fields' bytes in a fixed order, little-endian as every target is**, and never the bytes of a
// struct with padding, which holds whatever the memory held and would make one value two payloads with two digests.
static_assert(std::endian::native == std::endian::little, "a stored value is little-endian bytes");

/// Appends the bytes of `values`. `T` carries no padding, which the caller asserts where it is not a number.
template <class T, class Allocator>
    requires std::is_trivially_copyable_v<T>
void putValues(std::vector<std::byte, Allocator>& into, const std::span<const T> values) {
    const std::span<const std::byte> bytes = std::as_bytes(values);
    into.insert(into.end(), bytes.begin(), bytes.end());
}

/// Appends the bytes of one number. A struct goes as a run of one: a span is trivially copyable too, and taken as a
/// value it would be filed as its address.
template <class T, class Allocator>
    requires std::is_arithmetic_v<T>
void putValue(std::vector<std::byte, Allocator>& into, const T value) {
    const std::size_t at = into.size();
    into.resize(at + sizeof(T));
    std::memcpy(into.data() + at, &value, sizeof(T));
}

/// Appends the count of `values` in 32 bits, then their bytes.
template <class T, class Allocator>
    requires std::is_trivially_copyable_v<T>
void putRun(std::vector<std::byte, Allocator>& into, const std::span<const T> values) {
    assert(values.size() <= std::numeric_limits<std::uint32_t>::max());
    putValue(into, static_cast<std::uint32_t>(values.size()));
    putValues(into, values);
}

/// Makes `bytes` the first `count` of `from` and moves past them, or answers false where `from` holds fewer. This and
/// each `take` below leaves `from` as it was where it answers false.
[[nodiscard]] inline bool takeBytes(
    std::span<const std::byte>& from,
    const std::uint64_t count,
    std::span<const std::byte>& bytes
) {
    if (count > from.size()) {
        return false;
    }
    bytes = from.first(count);
    from = from.subspan(count);
    return true;
}

/// Reads a number off the front of `from`.
template <class T>
    requires std::is_arithmetic_v<T>
[[nodiscard]] bool takeValue(std::span<const std::byte>& from, T& value) {
    std::span<const std::byte> bytes;
    if (!takeBytes(from, sizeof(T), bytes)) {
        return false;
    }
    std::memcpy(&value, bytes.data(), sizeof(T));
    return true;
}

/// Makes `values` the next `count` of `from`. The count is untrusted: it is held to the bytes there are before anything
/// is allocated for it.
template <class T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] bool takeValues(std::span<const std::byte>& from, const std::uint64_t count, std::vector<T>& values) {
    std::span<const std::byte> bytes;
    if (count > from.size() / sizeof(T) || !takeBytes(from, count * sizeof(T), bytes)) {
        return false;
    }
    values.resize(count);
    // An empty vector may have no address, which `memcpy` may not be handed.
    if (!bytes.empty()) {
        std::memcpy(values.data(), bytes.data(), bytes.size());
    }
    return true;
}

/// Makes `values` the run `putRun` wrote.
template <class T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] bool takeRun(std::span<const std::byte>& from, std::vector<T>& values) {
    std::span<const std::byte> rest = from;
    std::uint32_t count = 0;
    if (!takeValue(rest, count) || !takeValues(rest, count, values)) {
        return false;
    }
    from = rest;
    return true;
}
} // namespace Common
