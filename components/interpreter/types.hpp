#pragma once

#include <cstdint>
#include <stdexcept>

namespace Interpreter
{
using Type_Code = std::uint32_t;

using Type_Short = std::int16_t;

using Type_Integer = std::int32_t;

using Type_Float = float;

union Data
{
    Type_Integer mInteger;
    Type_Float mFloat;
};

template <typename T>
T& getData(Data& data) {
    throw std::runtime_error("unsupported data type");
}

template <>
inline Type_Integer& getData(Data& data) {
    return data.mInteger;
}

template <>
inline Type_Float& getData(Data& data) {
    return data.mFloat;
}
} // namespace Interpreter
