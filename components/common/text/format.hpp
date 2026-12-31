#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

namespace Common {
namespace Details {
// Allow to convert complex arguments to C-style strings for format() function
template <typename T>
T argument(T value) noexcept {
    static_assert(std::is_scalar_v<T>, "printf takes a number, an enum or a pointer");
    return value;
}

template <typename T>
T const* argument(std::basic_string<T> const& value) noexcept {
    return value.c_str();
}

template <class T>
T nullTerminated(T value) noexcept {
    return value;
}

template <class T>
std::basic_string<T> nullTerminated(const std::basic_string_view<T>& value) noexcept {
    // Ensure string_view arguments are null-terminated by creating a string
    // TODO: Use a format function that doesn't require this workaround
    return std::string{ value };
}

// Requires some C++11 features:
// 1. std::string needs to be contiguous
// 2. std::snprintf with zero size (second argument) returns an output string size
// 3. variadic templates support
template <typename... Args>
std::string format(const char* fmt, Args const&... args) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the content's own printf-style strings
    const std::int32_t size = std::snprintf(nullptr, 0, fmt, argument(args)...);
    if (size < 0) {
        throw std::system_error(errno, std::generic_category(), "Failed to compute resulting string size");
    }
    // Note: snprintf also writes a trailing null character. We should remove it.
    std::string ret(static_cast<std::size_t>(size) + 1, '\0');
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): the content's own printf-style strings
    if (std::snprintf(ret.data(), ret.size(), fmt, argument(args)...) < 0) {
        throw std::system_error(errno, std::generic_category(), "Failed to format string");
    }
    ret.erase(static_cast<std::size_t>(size));
    return ret;
}
} // namespace Details

template <typename... Args>
std::string format(const char* fmt, Args const&... args) {
    return Details::format(fmt, Details::nullTerminated(args)...);
}

template <typename... Args>
std::string format(const std::string& fmt, Args const&... args) {
    return Details::format(fmt.c_str(), Details::nullTerminated(args)...);
}
} // namespace Common
