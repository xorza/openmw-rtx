#pragma once

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace RtxTool
{
    /// `text` as a JSON string, quotes included: a name comes from a file somebody wrote or from the
    /// process table, and one with a quote or a backslash in it would end the record there.
    std::string jsonString(std::string_view text);

    /// `value` as a JSON number at `decimals` decimals, or `null` where it is not finite, which JSON has no
    /// number for: a figure of no samples, which a reader such as Python's `json` refuses as `nan`.
    std::string jsonNumber(double value, std::int32_t decimals);

    /// `value` as a JSON number to `digits` significant digits, or `null` where it is not finite: a figure whose
    /// scale nobody knows ahead, as a card's counter.
    std::string jsonSignificant(double value, std::int32_t digits);

    /// Null where there is no value, and a fraction through `jsonNumber` like every other.
    template <class T>
    std::string jsonOptional(const std::optional<T>& value)
    {
        if (!value.has_value())
            return "null";
        if constexpr (std::is_floating_point_v<T>)
            return jsonNumber(*value, 4);
        else
            return std::format("{}", *value);
    }
}
