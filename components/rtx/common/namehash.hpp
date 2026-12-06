#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

namespace Rtx
{
    /// The hash of a map keyed by a name, which a `std::string_view` finds an entry of with no string made.
    struct NameHash
    {
        using is_transparent = void;
        std::size_t operator()(const std::string_view name) const { return std::hash<std::string_view>{}(name); }
    };
}
