#pragma once

#include <concepts>

#include <components/misc/bytebuffer.hpp>

namespace Rtx
{
    /// How a pass's output is written into a stored payload and read back out of one: `encode`
    /// appends it, and `decode` reads it and answers whether the payload held exactly one, so a
    /// payload of another length is a miss and never a half-read output. A decoder takes the payload
    /// whole where its output keeps the bytes as they stand (`ContentCodec<MadeChain>`), and reads it
    /// where it does not.
    template <class T>
    struct ContentCodec;

    /// Whether `T` has a `ContentCodec`: what a pass whose outputs are stored needs.
    template <class T>
    concept StoredOutput = requires(const T& value, T& read, Misc::ByteBuffer& payload) {
        ContentCodec<T>::encode(value, payload);
        { ContentCodec<T>::decode(payload, read) } -> std::same_as<bool>;
    };
}
