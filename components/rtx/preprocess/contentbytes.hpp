#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

#include <components/misc/bytebuffer.hpp>

namespace Rtx
{
    // **A stored output is its fields' bytes in a fixed order, little-endian as every target is**, and
    // never the struct's own bytes: a struct's padding holds whatever the memory held, which would make
    // one output two payloads with two digests.
    static_assert(std::endian::native == std::endian::little, "a stored output is little-endian bytes");

    /// The bytes a codec writes and reads, a value at a time.
    namespace ContentBytes
    {
        /// Appends `value`'s bytes to `into`.
        template <class T>
            requires std::is_arithmetic_v<T>
        void put(Misc::ByteBuffer& into, T value)
        {
            const std::size_t at = into.size();
            into.resize(at + sizeof(T));
            std::memcpy(into.data() + at, &value, sizeof(T));
        }

        /// Reads a value off the front of `from` and moves past it, answering whether `from` held one.
        template <class T>
            requires std::is_arithmetic_v<T>
        bool take(std::span<const std::byte>& from, T& value)
        {
            if (from.size() < sizeof(T))
                return false;
            std::memcpy(&value, from.data(), sizeof(T));
            from = from.subspan(sizeof(T));
            return true;
        }

        /// Appends a run of `values`: its count, then their bytes. `T` carries no padding, which the
        /// caller asserts where it is not a number.
        template <class T>
            requires std::is_trivially_copyable_v<T>
        void putRun(Misc::ByteBuffer& into, std::span<const T> values)
        {
            put(into, static_cast<std::uint32_t>(values.size()));
            const std::span<const std::byte> bytes = std::as_bytes(values);
            into.insert(into.end(), bytes.begin(), bytes.end());
        }

        /// Reads a run `putRun` wrote into `values` and moves past it, answering whether `from` held
        /// the whole of one.
        template <class T>
            requires std::is_trivially_copyable_v<T>
        bool takeRun(std::span<const std::byte>& from, std::vector<T>& values)
        {
            std::uint32_t count = 0;
            if (!take(from, count) || from.size() / sizeof(T) < count)
                return false;
            // `std::copy` and not `memcpy`, which an empty run hands two null pointers.
            values.resize(count);
            const std::span<const std::byte> run = from.first(std::size_t{ count } * sizeof(T));
            std::copy(run.begin(), run.end(), reinterpret_cast<std::byte*>(values.data()));
            from = from.subspan(run.size());
            return true;
        }
    }
}
